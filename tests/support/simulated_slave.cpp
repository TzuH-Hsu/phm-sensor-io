// SPDX-License-Identifier: Apache-2.0
#include "simulated_slave.hpp"

#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace phm::sensor_io::testing {

namespace {

constexpr std::uint8_t kReadHoldingRegisters = 0x03;
constexpr std::uint8_t kReadInputRegisters = 0x04;
constexpr std::uint8_t kWriteSingleRegister = 0x06;
constexpr std::uint8_t kExceptionBit = 0x80;
constexpr std::uint8_t kIllegalFunction = 0x01;
constexpr std::uint8_t kIllegalDataAddress = 0x02;
constexpr std::uint8_t kIllegalDataValue = 0x03;
constexpr std::uint16_t kMaxSlaveAddress = 247;
constexpr std::size_t kRequestLength = 8;
constexpr std::uint16_t kMaxReadCount = 125;
constexpr int kPollIntervalMs = 5;

[[noreturn]] void fail(const std::string& what) {
  throw std::system_error(errno, std::generic_category(), what);
}

std::uint16_t word_of(std::uint8_t high, std::uint8_t low) {
  return static_cast<std::uint16_t>((unsigned{high} << 8U) | unsigned{low});
}

std::vector<std::uint8_t> exception_reply(std::uint8_t slave, std::uint8_t function,
                                          std::uint8_t code) {
  return {slave, static_cast<std::uint8_t>(function | kExceptionBit), code};
}

void append_crc(std::vector<std::uint8_t>& frame) {
  const std::uint16_t crc = crc16_modbus(frame);
  frame.push_back(static_cast<std::uint8_t>(crc & 0xFFU));
  frame.push_back(static_cast<std::uint8_t>(crc >> 8U));
}

template <class T>
bool take(T& pending) {
  if (pending.count == 0) {
    return false;
  }
  --pending.count;
  return true;
}

bool take(std::size_t& pending) {
  if (pending == 0) {
    return false;
  }
  --pending;
  return true;
}

}  // namespace

std::uint16_t crc16_modbus(std::span<const std::uint8_t> bytes) noexcept {
  std::uint16_t crc = 0xFFFF;
  for (const std::uint8_t byte : bytes) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      const bool carry = (crc & 1U) != 0;
      crc = static_cast<std::uint16_t>(crc >> 1U);
      if (carry) {
        crc ^= 0xA001U;
      }
    }
  }
  return crc;
}

SimulatedSlave::SimulatedSlave(std::uint8_t slave_address)
    : master_fd_(posix_openpt(O_RDWR | O_NOCTTY)), address_(slave_address) {
  if (master_fd_ == -1) {
    fail("posix_openpt");
  }
  std::array<char, 128> name{};
  if (grantpt(master_fd_) == -1 || unlockpt(master_fd_) == -1 ||
      ptsname_r(master_fd_, name.data(), name.size()) != 0) {
    const int error = errno;
    close(master_fd_);
    errno = error;
    fail("pseudo-terminal setup");
  }
  device_ = name.data();
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
  slave_fd_ = open(name.data(), O_RDWR | O_NOCTTY);
  if (slave_fd_ == -1) {
    const int error = errno;
    close(master_fd_);
    errno = error;
    fail("open " + device_.string());
  }
  // Raw mode, so nothing is echoed or translated before libmodbus sets its own.
  termios settings{};
  tcgetattr(slave_fd_, &settings);
  cfmakeraw(&settings);
  tcsetattr(slave_fd_, TCSANOW, &settings);
  thread_ = std::thread([this] { serve(); });
}

SimulatedSlave::~SimulatedSlave() {
  stop_ = true;
  thread_.join();
  close(slave_fd_);
  close(master_fd_);
}

std::filesystem::path SimulatedSlave::device() const { return device_; }

// The signature is the one issue #1 gives.
// NOLINTNEXTLINE(performance-unnecessary-value-param)
void SimulatedSlave::set_input_registers(std::uint16_t first, std::vector<std::uint16_t> words) {
  const std::scoped_lock lock(mutex_);
  auto address = first;
  for (const std::uint16_t word : words) {
    input_[address++] = word;
  }
}

// The signature is the one issue #1 gives.
// NOLINTNEXTLINE(performance-unnecessary-value-param)
void SimulatedSlave::set_holding_registers(std::uint16_t first, std::vector<std::uint16_t> words) {
  const std::scoped_lock lock(mutex_);
  auto address = first;
  for (const std::uint16_t word : words) {
    holding_[address++] = word;
  }
}

void SimulatedSlave::set_address_register(std::uint16_t address_register, AddressApply apply) {
  const std::scoped_lock lock(mutex_);
  address_register_ = {
      .address = address_register, .apply = apply, .written = address_, .reported = {}};
}

void SimulatedSlave::power_cycle() {
  const std::scoped_lock lock(mutex_);
  if (address_register_) {
    address_ = address_register_->written;
  }
}

void SimulatedSlave::report_address_register_as(std::uint16_t value) {
  const std::scoped_lock lock(mutex_);
  if (!address_register_) {
    throw std::logic_error("report_address_register_as() before set_address_register()");
  }
  address_register_->reported = value;
}

void SimulatedSlave::stay_silent(std::size_t count) {
  const std::scoped_lock lock(mutex_);
  silent_ = count;
}

void SimulatedSlave::corrupt_crc(std::size_t count) {
  const std::scoped_lock lock(mutex_);
  corrupt_crc_ = count;
}

void SimulatedSlave::reply_from_address(std::uint8_t address, std::size_t count) {
  const std::scoped_lock lock(mutex_);
  address_override_ = {.value = address, .count = count};
}

void SimulatedSlave::reply_with_function(std::uint8_t function, std::size_t count) {
  const std::scoped_lock lock(mutex_);
  function_override_ = {.value = function, .count = count};
}

void SimulatedSlave::reply_with_byte_count(std::uint8_t byte_count, std::size_t count) {
  const std::scoped_lock lock(mutex_);
  byte_count_override_ = {.value = byte_count, .count = count};
}

void SimulatedSlave::reply_exception(std::uint8_t exception_code, std::size_t count) {
  const std::scoped_lock lock(mutex_);
  exception_ = {.value = exception_code, .count = count};
}

void SimulatedSlave::reply_late(std::chrono::milliseconds delay, std::size_t count) {
  const std::scoped_lock lock(mutex_);
  late_ = {.value = delay, .count = count};
}

void SimulatedSlave::truncate_reply(std::size_t length, std::size_t count) {
  const std::scoped_lock lock(mutex_);
  truncated_ = {.value = length, .count = count};
}

void SimulatedSlave::send_in_pieces(std::size_t piece, std::chrono::microseconds interval,
                                    std::size_t count) {
  const std::scoped_lock lock(mutex_);
  pieces_ = {.value = {.length = piece, .interval = interval}, .count = count};
}

void SimulatedSlave::send_noise_until(const std::function<bool()>& stop) const {
  constexpr std::array<std::uint8_t, 1> kNoise{0x55};
  while (!stop()) {
    write_all(kNoise);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

void SimulatedSlave::hold_replies_until(std::function<bool()> release) {
  const std::scoped_lock lock(mutex_);
  release_ = std::move(release);
}

std::size_t SimulatedSlave::requests_received() const {
  const std::scoped_lock lock(mutex_);
  return frames_.size();
}

std::vector<std::vector<std::uint8_t>> SimulatedSlave::request_frames() const {
  const std::scoped_lock lock(mutex_);
  return frames_;
}

std::vector<SimulatedSlave::FrameTimes> SimulatedSlave::request_times() const {
  const std::scoped_lock lock(mutex_);
  return times_;
}

void SimulatedSlave::serve() {
  std::vector<std::uint8_t> pending;
  std::array<std::uint8_t, 256> buffer{};
  while (!stop_) {
    pollfd poll_fd{.fd = master_fd_, .events = POLLIN, .revents = 0};
    if (poll(&poll_fd, 1, kPollIntervalMs) <= 0 ||
        (static_cast<unsigned>(poll_fd.revents) & static_cast<unsigned>(POLLIN)) == 0U) {
      continue;
    }
    const ssize_t length = ::read(master_fd_, buffer.data(), buffer.size());
    if (length <= 0) {
      continue;
    }
    const auto arrived = std::chrono::steady_clock::now();
    const auto received = std::span(buffer).first(static_cast<std::size_t>(length));
    pending.insert(pending.end(), received.begin(), received.end());
    while (pending.size() >= kRequestLength) {
      Request request{};
      std::copy_n(pending.begin(), kRequestLength, request.begin());
      pending.erase(pending.begin(), std::next(pending.begin(), kRequestLength));
      handle(request, arrived);
    }
  }
}

void SimulatedSlave::handle(const Request& request,
                            std::chrono::steady_clock::time_point received) {
  std::vector<std::uint8_t> reply;
  std::function<bool()> release;
  std::optional<std::chrono::milliseconds> late;
  std::optional<Pieces> pieces;
  std::size_t index = 0;
  {
    const std::scoped_lock lock(mutex_);
    index = frames_.size();
    frames_.emplace_back(request.begin(), request.end());
    times_.push_back({.request_received = received, .reply_sent = std::nullopt});
    reply = reply_to(request);
    release = release_;
    if (!reply.empty() && take(late_)) {
      late = late_.value;
    }
    if (!reply.empty() && take(truncated_)) {
      reply.resize(std::min(reply.size(), truncated_.value));
    }
    if (!reply.empty() && take(pieces_)) {
      pieces = pieces_.value;
    }
  }
  if (reply.empty()) {
    return;
  }
  if (late) {
    std::this_thread::sleep_until(received + *late);
  }
  while (release && !release() && !stop_) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (pieces) {
    write_pieces(reply, *pieces);
  } else {
    write_all(reply);
  }
  const auto sent = std::chrono::steady_clock::now();
  const std::scoped_lock lock(mutex_);
  times_.at(index).reply_sent = sent;
}

std::vector<std::uint8_t> SimulatedSlave::reply_to(const Request& request) {
  const auto [slave, function, first_high, first_low, count_high, count_low, crc_low, crc_high] =
      request;
  if (crc16_modbus(std::span(request).first(kRequestLength - 2)) != word_of(crc_high, crc_low) ||
      slave != address_ || take(silent_)) {
    return {};
  }
  const std::uint16_t first = word_of(first_high, first_low);
  const std::uint16_t count_or_value = word_of(count_high, count_low);
  std::vector<std::uint8_t> reply;
  if (take(exception_)) {
    reply = exception_reply(address_, function, exception_.value);
  } else if (function == kWriteSingleRegister) {
    reply = write_reply(first, count_or_value);
  } else {
    reply = read_reply(function, first, count_or_value);
  }
  if (take(address_override_)) {
    reply.at(0) = address_override_.value;
  }
  if (take(function_override_)) {
    reply.at(1) = function_override_.value;
  }
  if (take(byte_count_override_)) {
    reply.resize(3 + std::size_t{byte_count_override_.value});  // pads with zero bytes
    reply.at(2) = byte_count_override_.value;
  }
  append_crc(reply);
  if (take(corrupt_crc_)) {
    reply.back() ^= 0x01U;
  }
  return reply;
}

std::vector<std::uint8_t> SimulatedSlave::read_reply(std::uint8_t function, std::uint16_t first,
                                                     std::uint16_t count) const {
  const std::map<std::uint16_t, std::uint16_t>* registers = nullptr;
  if (function == kReadHoldingRegisters) {
    registers = &holding_;
  } else if (function == kReadInputRegisters) {
    registers = &input_;
  } else {
    return exception_reply(address_, function, kIllegalFunction);
  }
  if (count == 0 || count > kMaxReadCount) {
    return exception_reply(address_, function, kIllegalDataAddress);
  }
  std::vector<std::uint8_t> reply{address_, function, static_cast<std::uint8_t>(count * 2)};
  for (std::uint32_t address = first; address < std::uint32_t{first} + count; ++address) {
    if (function == kReadHoldingRegisters && address_register_ &&
        address == address_register_->address) {
      const std::uint16_t word = address_register_->reported.value_or(address_register_->written);
      reply.push_back(static_cast<std::uint8_t>(word >> 8U));
      reply.push_back(static_cast<std::uint8_t>(word & 0xFFU));
      continue;
    }
    const auto found = registers->find(static_cast<std::uint16_t>(address));
    if (found == registers->end()) {
      return exception_reply(address_, function, kIllegalDataAddress);
    }
    reply.push_back(static_cast<std::uint8_t>(found->second >> 8U));
    reply.push_back(static_cast<std::uint8_t>(found->second & 0xFFU));
  }
  return reply;
}

std::vector<std::uint8_t> SimulatedSlave::write_reply(std::uint16_t address, std::uint16_t value) {
  const auto refused = [this](std::uint8_t code) {
    return exception_reply(address_, kWriteSingleRegister, code);
  };
  if (!address_register_) {
    return refused(kIllegalFunction);
  }
  if (address != address_register_->address) {
    return refused(kIllegalDataAddress);
  }
  if (value == 0 || value > kMaxSlaveAddress) {
    return refused(kIllegalDataValue);
  }
  std::vector<std::uint8_t> reply{address_,
                                  kWriteSingleRegister,
                                  static_cast<std::uint8_t>(address >> 8U),
                                  static_cast<std::uint8_t>(address & 0xFFU),
                                  static_cast<std::uint8_t>(value >> 8U),
                                  static_cast<std::uint8_t>(value & 0xFFU)};
  address_register_->written = static_cast<std::uint8_t>(value);
  if (address_register_->apply == AddressApply::immediately) {
    address_ = address_register_->written;
  }
  return reply;
}

void SimulatedSlave::write_pieces(std::span<const std::uint8_t> bytes, const Pieces& pieces) const {
  // Against one start time, so a late wake-up does not delay the pieces after it.
  auto due = std::chrono::steady_clock::now();
  while (!bytes.empty() && !stop_) {
    std::this_thread::sleep_until(due);
    due += pieces.interval;
    const std::size_t length = std::min(pieces.length, bytes.size());
    write_all(bytes.first(length));
    bytes = bytes.subspan(length);
  }
}

void SimulatedSlave::write_all(std::span<const std::uint8_t> bytes) const {
  while (!bytes.empty()) {
    const ssize_t written = ::write(master_fd_, bytes.data(), bytes.size());
    if (written <= 0) {
      return;
    }
    bytes = bytes.subspan(static_cast<std::size_t>(written));
  }
}

}  // namespace phm::sensor_io::testing
