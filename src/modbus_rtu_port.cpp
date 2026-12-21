// SPDX-License-Identifier: Apache-2.0
//
// The Modbus RTU transport. The only file that includes <modbus.h>.
//
// libmodbus opens the device, applies the serial settings, frames the request
// with its CRC and sends it. The reply is received here (receive_reply()), not
// with libmodbus's receive functions: libmodbus starts its byte timeout again
// with every byte, so a reply that trickles in has no limit as a whole, and its
// read functions turn an exception code they do not know into a generic error
// and lose it.
//
// Line state before every request frame, the first attempt of a read as well
// as each retry (prepare_line()): the line must have been silent for the RTU
// inter-frame silence since the last frame sent or received on the port, and
// the receive buffer is discarded, so a reply that arrives after its read has
// given up is never taken as the start of the next request's reply.
#include "modbus_rtu_port.hpp"

#include <modbus.h>
#include <poll.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "port_resolution.hpp"

namespace phm::sensor_io::detail {

namespace {

constexpr std::uint8_t kWriteSingleRegister = 0x06;
constexpr std::uint8_t kExceptionBit = 0x80;
constexpr std::size_t kCrcLength = 2;
// slave, function, byte count
constexpr std::size_t kReplyHeaderLength = 3;
// slave, function, exception code, CRC
constexpr std::size_t kExceptionReplyLength = 3 + kCrcLength;
// slave, function, register address, value, CRC
constexpr std::size_t kWriteReplyLength = 6 + kCrcLength;

using Clock = std::chrono::steady_clock;

struct ModbusCloser {
  void operator()(modbus_t* context) const noexcept {
    modbus_close(context);
    modbus_free(context);
  }
};
using Context = std::unique_ptr<modbus_t, ModbusCloser>;

char parity_letter(Parity parity) noexcept {
  switch (parity) {
    case Parity::none:
      return 'N';
    case Parity::odd:
      return 'O';
    case Parity::even:
      break;
  }
  return 'E';
}

bool is_retried(Fault fault) noexcept {
  return fault == Fault::no_reply || fault == Fault::crc_mismatch ||
         fault == Fault::malformed_reply;
}

// One request frame and its reply.
struct Attempt {
  bool sent = false;
  Fault fault = Fault::none;
  std::optional<std::uint8_t> exception_code;
  std::vector<std::uint16_t> words;
};

// The registers in the data field of a valid reply, high byte first.
std::vector<std::uint16_t> words_of(std::span<const std::uint8_t> data) {
  std::vector<std::uint16_t> words;
  words.reserve(data.size() / 2);
  for (auto rest = data; rest.size() >= 2; rest = rest.subspan(2)) {
    const unsigned high = rest.front();
    const unsigned low = rest.subspan(1).front();
    words.push_back(static_cast<std::uint16_t>((high << 8U) | low));
  }
  return words;
}

// A request before its CRC: slave, function, register address, then the number
// of registers to read or the value to write, high bytes first.
using Request = std::array<std::uint8_t, 6>;

Request make_request(std::uint8_t slave, std::uint8_t function, std::uint16_t register_address,
                     std::uint16_t count_or_value) {
  return {
      slave,
      function,
      static_cast<std::uint8_t>(register_address >> 8U),
      static_cast<std::uint8_t>(register_address & 0xFFU),
      static_cast<std::uint8_t>(count_or_value >> 8U),
      static_cast<std::uint8_t>(count_or_value & 0xFFU),
  };
}

// Checks the reply to `request` and takes its registers when the request was a
// read. The CRC has been verified, except in a reply from another slave address.
Attempt parse_reply(std::span<const std::uint8_t> reply, const Request& request) {
  const auto [slave, function, address_high, address_low, count_high, count_low] = request;
  Attempt attempt{.sent = true, .fault = Fault::malformed_reply, .exception_code = {}, .words = {}};
  if (reply.size() < kExceptionReplyLength) {
    return attempt;
  }
  std::array<std::uint8_t, kReplyHeaderLength> header{};
  std::ranges::copy(reply.first(kReplyHeaderLength), header.begin());
  const auto [reply_slave, reply_function, third] = header;
  if (reply_slave != slave) {
    return attempt;
  }
  if (reply_function == (function | kExceptionBit)) {
    if (reply.size() == kExceptionReplyLength) {
      attempt.fault = Fault::exception_response;
      attempt.exception_code = third;  // the exception code
    }
    return attempt;
  }
  if (function == kWriteSingleRegister) {
    // The reply to a write repeats the request.
    if (reply.size() == request.size() + kCrcLength &&
        std::ranges::equal(reply.first(request.size()), request)) {
      attempt.fault = Fault::none;
    }
    return attempt;
  }
  const std::size_t byte_count = ((std::size_t{count_high} << 8U) | count_low) * 2;
  if (reply_function != function || third != byte_count ||
      reply.size() != kReplyHeaderLength + byte_count + kCrcLength) {
    return attempt;
  }
  attempt.fault = Fault::none;
  attempt.words = words_of(reply.subspan(kReplyHeaderLength, byte_count));
  return attempt;
}

bool is_write(const Request& request) noexcept {
  return std::get<1>(request) == kWriteSingleRegister;
}

// The length of the valid reply to `request`; an exception response is shorter.
std::size_t reply_length(const Request& request) noexcept {
  if (is_write(request)) {
    return kWriteReplyLength;
  }
  const std::size_t count = (std::size_t{std::get<4>(request)} << 8U) | std::get<5>(request);
  return kReplyHeaderLength + (count * 2) + kCrcLength;
}

// CRC-16/MODBUS (polynomial 0xA001 reflected, initial 0xFFFF). Over a whole
// frame, its own CRC included, it is 0 when the frame is intact.
std::uint16_t crc16(std::span<const std::uint8_t> bytes) noexcept {
  unsigned crc = 0xFFFF;
  for (const std::uint8_t byte : bytes) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 1U) != 0 ? (crc >> 1U) ^ 0xA001U : crc >> 1U;
    }
  }
  return static_cast<std::uint16_t>(crc);
}

// The length of the frame that begins with `bytes`, or empty while its first 3
// bytes are not all there. It knows every function code libmodbus does, not
// only those this library requests, so that a whole reply with another function
// code is told apart from a corrupted one.
std::optional<std::size_t> frame_length(std::span<const std::uint8_t> bytes) noexcept {
  if (bytes.size() < kReplyHeaderLength) {
    return std::nullopt;
  }
  std::array<std::uint8_t, kReplyHeaderLength> header{};
  std::ranges::copy(bytes.first(kReplyHeaderLength), header.begin());
  const auto [slave, function, third] = header;
  switch (function) {
    case MODBUS_FC_READ_COILS:
    case MODBUS_FC_READ_DISCRETE_INPUTS:
    case MODBUS_FC_READ_HOLDING_REGISTERS:
    case MODBUS_FC_READ_INPUT_REGISTERS:
    case MODBUS_FC_REPORT_SLAVE_ID:
    case MODBUS_FC_WRITE_AND_READ_REGISTERS:
      return kReplyHeaderLength + third + kCrcLength;  // `third` is the byte count
    case MODBUS_FC_WRITE_SINGLE_COIL:
    case MODBUS_FC_WRITE_SINGLE_REGISTER:
    case MODBUS_FC_WRITE_MULTIPLE_COILS:
    case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
      return kWriteReplyLength;
    case MODBUS_FC_MASK_WRITE_REGISTER:
      return kWriteReplyLength + 2;  // two masks instead of one value
    default:
      return kExceptionReplyLength;
  }
}

// How long the reply to one request may take.
struct ReplyTimes {
  Clock::duration to_begin;     // until its first byte
  Clock::duration to_complete;  // from its first byte to its last
};

// A received frame, or the fault when there is none.
struct Reply {
  Fault fault = Fault::none;
  std::array<std::uint8_t, MODBUS_RTU_MAX_ADU_LENGTH> buffer{};
  std::size_t length = 0;  // of the frame in `buffer`, when fault is none
};

// Waits until bytes arrive on the open device `line`, but not past `deadline`,
// and reads them into `space`. After `deadline` it still takes, without waiting,
// what the system has already received. Returns how many bytes it read, 0 when
// none arrived in time, or -1 when the device failed.
ssize_t read_until(int line, Clock::time_point deadline, std::span<std::uint8_t> space) noexcept {
  for (;;) {
    // poll() takes milliseconds: rounded up, so it never ends before the deadline.
    const auto left = std::max(deadline - Clock::now(), Clock::duration::zero());
    const auto wait_ms = std::chrono::ceil<std::chrono::milliseconds>(left).count();
    pollfd events{.fd = line, .events = POLLIN, .revents = 0};
    const int ready = poll(&events, 1, static_cast<int>(wait_ms));
    if (ready == 0) {
      return 0;
    }
    const ssize_t count = ready == -1 ? -1 : ::read(line, space.data(), space.size());
    if (count > 0) {
      return count;
    }
    if (count == 0 || (errno != EINTR && errno != EAGAIN)) {
      return -1;  // 0 from read(): the device is gone
    }
  }
}

// Receives one frame from the open device `line`. The frame ends where its
// header says; bytes after it are ignored. Its CRC is not checked here.
//
// The second limit covers the whole frame and not the gaps in it, so it does
// not matter in what pieces an adapter hands the bytes over. Bytes that are
// already there when a limit has passed still count: a process that was not
// scheduled in time does not lose a reply that arrived in time.
Reply receive_reply(int line, const ReplyTimes& times) {
  Reply reply;
  std::size_t received = 0;
  auto deadline = Clock::now() + times.to_begin;
  for (;;) {
    const bool last_look = received > 0 && Clock::now() >= deadline;
    const ssize_t count = read_until(line, deadline, std::span(reply.buffer).subspan(received));
    if (count <= 0) {
      reply.fault = count == 0 ? Fault::no_reply : Fault::io_error;
      return reply;
    }
    if (received == 0) {
      deadline = Clock::now() + times.to_complete;
    }
    received += static_cast<std::size_t>(count);
    reply.length = frame_length(std::span(reply.buffer).first(received)).value_or(0);
    if (reply.length > reply.buffer.size()) {
      reply.fault = Fault::malformed_reply;  // longer than any RTU frame
      return reply;
    }
    if (reply.length != 0 && received >= reply.length) {
      return reply;
    }
    if (last_look) {
      reply.fault = Fault::no_reply;
      return reply;
    }
  }
}

// One request frame on an open context and its reply.
Attempt transact(modbus_t* context, const Request& request, const ReplyTimes& times) {
  if (modbus_set_slave(context, request.front()) == -1) {
    return Attempt{.sent = false, .fault = Fault::io_error, .exception_code = {}, .words = {}};
  }
  if (modbus_send_raw_request(context, request.data(), static_cast<int>(request.size())) == -1) {
    return Attempt{.sent = false, .fault = Fault::io_error, .exception_code = {}, .words = {}};
  }
  const Reply reply = receive_reply(modbus_get_socket(context), times);
  if (reply.fault != Fault::none) {
    return Attempt{.sent = true, .fault = reply.fault, .exception_code = {}, .words = {}};
  }
  const auto frame = std::span(reply.buffer).first(reply.length);
  // A reply from another slave address is malformed_reply, whatever its CRC.
  if (frame.front() == request.front() && crc16(frame) != 0) {
    return Attempt{.sent = true, .fault = Fault::crc_mismatch, .exception_code = {}, .words = {}};
  }
  return parse_reply(frame, request);
}

// A context for `config` with its device open, or empty when it cannot be opened.
Context open_device(const PortConfig& config) noexcept {
  Context context{modbus_new_rtu(config.device.c_str(), static_cast<int>(config.serial.baud),
                                 parity_letter(config.serial.parity), 8, config.serial.stop_bits)};
  if (!context) {
    return context;
  }
  // These rules are the only retries; libmodbus neither reconnects nor
  // flushes on its own.
  modbus_set_error_recovery(context.get(), MODBUS_ERROR_RECOVERY_NONE);
  if (modbus_connect(context.get()) == -1) {
    context.reset();  // modbus_close() on a context that failed to connect is harmless
  }
  return context;
}

}  // namespace

std::chrono::microseconds inter_frame_silence(std::uint32_t baud) noexcept {
  constexpr std::uint32_t kFixedAbove = 19200;
  constexpr std::chrono::microseconds kFixedSilence{1750};
  if (baud > kFixedAbove) {
    return kFixedSilence;
  }
  // 3.5 characters of 11 bits: 38.5 bit times, rounded up to whole microseconds.
  constexpr std::uint64_t kBitTimesMicro = 38'500'000;
  const std::uint64_t rate = std::max<std::uint32_t>(baud, 1);
  return std::chrono::microseconds{static_cast<std::int64_t>((kBitTimesMicro + rate - 1) / rate)};
}

std::chrono::microseconds reply_limit(const SerialSettings& serial, std::size_t length) noexcept {
  // Added once to every reply: the time an adapter and the system take to hand
  // over received bytes (USB serial adapters commonly hold them for up to
  // 16 ms), and a slave clock that runs slow.
  constexpr std::chrono::milliseconds kMargin{100};
  // The longest gap RTU allows inside a frame, after each character.
  constexpr std::uint32_t kFixedGapAbove = 19200;
  constexpr std::uint64_t kFixedGapMicros = 750;
  constexpr std::uint64_t kCharacterMicro = 1'000'000;
  constexpr std::uint64_t kCharacterAndGapMicro = 2'500'000;  // and 1.5 characters
  // A start bit and 8 data bits, then the parity and stop bits.
  const std::uint64_t bits_per_character =
      9U + (serial.parity == Parity::none ? 0U : 1U) + serial.stop_bits;
  const std::uint64_t bits = length * bits_per_character;
  const std::uint64_t rate = std::max<std::uint32_t>(serial.baud, 1);
  const bool fixed_gap = serial.baud > kFixedGapAbove;
  const std::uint64_t bit_times = bits * (fixed_gap ? kCharacterMicro : kCharacterAndGapMicro);
  const std::uint64_t micros =
      ((bit_times + rate - 1) / rate) + (fixed_gap ? length * kFixedGapMicros : 0);
  return std::chrono::microseconds{static_cast<std::int64_t>(micros)} + kMargin;
}

namespace {

// Waits until the line has been silent for `silence` since the last frame
// sent or received on it, discarding whatever arrives meanwhile.
//
// `last_exchange` is when the last request frame's exchange ended: its reply
// was received, or the wait for it ended. Every byte received after that is
// still in the receive buffer, so an empty buffer once `silence` has passed
// since `last_exchange` means the line has been silent that long. Otherwise
// (bytes arrived, at an unknown time, or nothing is known about the line yet)
// the buffer is discarded and the line watched until it stays quiet for
// `silence`, or until `give_up`, so a noisy line cannot hold a read forever.
// Returns whether the line went silent.
bool prepare_line(modbus_t* context,
                  std::optional<std::chrono::steady_clock::time_point> last_exchange,
                  std::chrono::microseconds silence,
                  std::chrono::steady_clock::time_point give_up) {
  if (last_exchange) {
    std::this_thread::sleep_until(*last_exchange + silence);
  }
  // poll() takes milliseconds, so the watched silence rounds up.
  const int silence_ms =
      static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(silence).count());
  bool quiet_since_last_exchange = last_exchange.has_value();
  bool silent = true;
  for (;;) {
    pollfd line{.fd = modbus_get_socket(context), .events = POLLIN, .revents = 0};
    const int ready = poll(&line, 1, quiet_since_last_exchange ? 0 : silence_ms);
    if (ready == -1 && errno == EINTR) {
      continue;  // interrupted before the silence was over: watch again
    }
    constexpr auto kLineError = static_cast<unsigned>(POLLERR | POLLHUP | POLLNVAL);
    if (ready <= 0 || (static_cast<unsigned>(line.revents) & kLineError) != 0U) {
      break;  // silent long enough; a device error is left to the send to report
    }
    modbus_flush(context);  // discarded bytes are not reported
    quiet_since_last_exchange = false;
    if (std::chrono::steady_clock::now() >= give_up) {
      silent = false;
      break;
    }
  }
  modbus_flush(context);  // anything that arrived since the last check
  return silent;
}

// Sends `request` once on the open `context` and adds its outcome to
// `exchange`. `last_exchange` is the port's state. Every request of the port,
// read or write, goes through here, so the limits for its reply are set here.
//
// On a line that does not go quiet a read is still sent, since it changes
// nothing, but a write is not: it could be carried out while its reply is lost
// in the noise.
void send_once(const PortConfig& config, const Request& request, modbus_t* context,
               std::optional<std::chrono::steady_clock::time_point>& last_exchange,
               Exchange& exchange) {
  // The silence itself is not counted in the time a noisy line gets: at 1200
  // baud it is longer than the shortest response timeout.
  const std::chrono::microseconds silence = inter_frame_silence(config.serial.baud);
  const bool silent = prepare_line(context, last_exchange, silence,
                                   Clock::now() + silence + config.transaction.response_timeout);
  if (!silent && is_write(request)) {
    exchange.fault = Fault::no_reply;
    last_exchange.reset();  // bytes were discarded, so the next request watches the line again
    return;
  }
  Attempt attempt = transact(context, request,
                             {.to_begin = config.transaction.response_timeout,
                              .to_complete = reply_limit(config.serial, reply_length(request))});
  if (attempt.sent) {
    ++exchange.attempts;
    last_exchange = std::chrono::steady_clock::now();
  }
  exchange.fault = attempt.fault;
  exchange.exception_code = attempt.exception_code;
  exchange.words = std::move(attempt.words);
}

}  // namespace

struct ModbusRtuPort::State {
  PortConfig config;
  Context context;  // empty while the device is closed
  // When the last request frame on this port finished: its reply was received,
  // or the wait for it ended. Empty before the first one.
  std::optional<std::chrono::steady_clock::time_point> last_exchange;
};

ModbusRtuPort::ModbusRtuPort(PortConfig config)
    : state_(std::make_unique<State>(
          State{.config = std::move(config), .context = nullptr, .last_exchange = {}})) {}

ModbusRtuPort::~ModbusRtuPort() = default;

bool ModbusRtuPort::open(const DeviceIdentity& expected) noexcept {
  assert(!state_->context);
  const auto& path = state_->config.device;
  // Opening applies this port's serial settings, so a path that already leads
  // to another device, perhaps one in use, is not opened at all.
  if (device_identity(path) != expected) {
    return false;
  }
  auto context = open_device(state_->config);
  // The link may have moved, or an enumeration-order name been recycled, while
  // the device was opened: confirm that both still are the reserved node.
  if (!context || device_identity(modbus_get_socket(context.get())) != expected ||
      device_identity(path) != expected) {
    return false;
  }
  state_->context = std::move(context);
  return true;
}

void ModbusRtuPort::close() noexcept {
  // The next open watches the line for the full inter-frame silence.
  state_->last_exchange.reset();
  state_->context.reset();
}

Exchange ModbusRtuPort::read_registers(std::uint8_t slave, ReadFunction function,
                                       std::uint16_t first, std::uint16_t count) {
  assert(state_->context);
  const Request request = make_request(slave, static_cast<std::uint8_t>(function), first, count);
  const unsigned max_attempts = 1U + state_->config.transaction.retries;
  Exchange exchange;
  send_once(state_->config, request, state_->context.get(), state_->last_exchange, exchange);
  while (is_retried(exchange.fault) && exchange.attempts < max_attempts) {
    send_once(state_->config, request, state_->context.get(), state_->last_exchange, exchange);
  }
  return exchange;
}

Exchange ModbusRtuPort::write_register(std::uint8_t slave, std::uint16_t register_address,
                                       std::uint16_t value) {
  assert(state_->context);
  Exchange exchange;
  send_once(state_->config, make_request(slave, kWriteSingleRegister, register_address, value),
            state_->context.get(), state_->last_exchange, exchange);
  return exchange;
}

}  // namespace phm::sensor_io::detail
