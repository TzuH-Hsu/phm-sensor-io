// SPDX-License-Identifier: Apache-2.0
//
// A simulated Modbus RTU slave for the unit tests. Test code, not installed.
//
// It opens a pseudo-terminal pair and serves the master side from its own
// thread; device() is the other side's path, which a test puts in
// PortConfig::device. The library under test then talks to it through
// libmodbus exactly as to a real serial device: no hardware, no root, no
// fixed device path.
//
// It answers Read Holding Registers (0x03) and Read Input Registers (0x04)
// requests addressed to its slave address from the registers set with
// set_holding_registers() and set_input_registers(); a request for a register
// that was never set gets exception 0x02 (illegal data address), another
// function exception 0x01. With set_address_register() it also answers Write
// Single Register (0x06) on that register, which changes its slave address. A
// request with a bad CRC or for another slave address gets no reply, as on a
// real bus. Every request frame is recorded.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace phm::sensor_io::testing {

// CRC-16/MODBUS of `bytes` (polynomial 0xA001 reflected, initial 0xFFFF).
// On the wire it is sent low byte first.
[[nodiscard]] std::uint16_t crc16_modbus(std::span<const std::uint8_t> bytes) noexcept;

class SimulatedSlave {
 public:
  explicit SimulatedSlave(std::uint8_t slave_address);  // opens the pty pair, starts serving
  ~SimulatedSlave();                                    // stops the thread, closes the pty
  SimulatedSlave(const SimulatedSlave&) = delete;
  SimulatedSlave& operator=(const SimulatedSlave&) = delete;
  SimulatedSlave(SimulatedSlave&&) = delete;
  SimulatedSlave& operator=(SimulatedSlave&&) = delete;

  [[nodiscard]] std::filesystem::path device() const;  // path to put in PortConfig::device

  void set_input_registers(std::uint16_t first, std::vector<std::uint16_t> words);
  void set_holding_registers(std::uint16_t first, std::vector<std::uint16_t> words);

  // Function 0x06 on `address_register` changes this slave's address: at once,
  // or only at power_cycle(). The reply to the write still comes from the old
  // address. Until it is written, the register reads as the slave's address. A
  // value outside 1-247 gets exception 0x03 (illegal data value), a write to
  // another register exception 0x02.
  enum class AddressApply : std::uint8_t { immediately, after_power_cycle };
  void set_address_register(std::uint16_t address_register, AddressApply apply);
  // Applies the address last written to the address register.
  void power_cycle();
  // The address register reads back as `value`, whatever was written.
  void report_address_register_as(std::uint16_t value);

  // Faults for the next `count` requests addressed to this slave; after them
  // the slave answers normally. Several faults can apply to one reply.
  void stay_silent(std::size_t count);
  void corrupt_crc(std::size_t count);  // flips the lowest bit of the last CRC byte
  void reply_from_address(std::uint8_t address, std::size_t count);
  void reply_with_function(std::uint8_t function, std::size_t count);
  // Sets the byte count field to `byte_count` and sends that many data bytes.
  void reply_with_byte_count(std::uint8_t byte_count, std::size_t count);
  void reply_exception(std::uint8_t exception_code, std::size_t count);
  // Sends the next `count` replies `delay` after their request arrived. The
  // delay is spent on the serving thread, so a request that arrives meanwhile
  // is read only after the late reply has been written.
  void reply_late(std::chrono::milliseconds delay, std::size_t count);
  // Sends only the first `length` bytes of the next `count` replies.
  void truncate_reply(std::size_t length, std::size_t count);
  // Sends the next `count` replies in pieces of `piece` bytes, one every
  // `interval`, the first at once.
  void send_in_pieces(std::size_t piece, std::chrono::microseconds interval, std::size_t count);
  // Puts a byte that belongs to no reply on the line every millisecond until
  // `stop` returns true. Runs on the caller's thread.
  void send_noise_until(const std::function<bool()>& stop) const;
  // Holds every reply until `release` returns true (for the concurrency test of #57).
  void hold_replies_until(std::function<bool()> release);

  [[nodiscard]] std::size_t requests_received() const;
  [[nodiscard]] std::vector<std::vector<std::uint8_t>> request_frames() const;

  // When one request frame arrived and, if the slave answered it, when the
  // last byte of the reply was written; on a steady clock.
  struct FrameTimes {
    std::chrono::steady_clock::time_point request_received;
    std::optional<std::chrono::steady_clock::time_point> reply_sent;
  };
  // One entry per request frame, in the order of request_frames().
  [[nodiscard]] std::vector<FrameTimes> request_times() const;

 private:
  template <class T>
  struct Pending {
    T value{};
    std::size_t count = 0;
  };

  // slave, function, first (2), count or value (2), CRC (2): every 0x03, 0x04
  // and 0x06 request.
  using Request = std::array<std::uint8_t, 8>;

  void serve();
  void handle(const Request& request, std::chrono::steady_clock::time_point received);
  // The reply to `request` with the pending faults applied; empty for none.
  std::vector<std::uint8_t> reply_to(const Request& request);
  std::vector<std::uint8_t> read_reply(std::uint8_t function, std::uint16_t first,
                                       std::uint16_t count) const;
  // The reply to a 0x06 request, which is carried out.
  std::vector<std::uint8_t> write_reply(std::uint16_t address, std::uint16_t value);
  void write_all(std::span<const std::uint8_t> bytes) const;
  struct Pieces {
    std::size_t length = 0;
    std::chrono::microseconds interval{0};
  };
  void write_pieces(std::span<const std::uint8_t> bytes, const Pieces& pieces) const;

  int master_fd_ = -1;
  int slave_fd_ = -1;  // held open so the master side never sees a hang-up
  std::filesystem::path device_;

  struct AddressRegister {
    std::uint16_t address = 0;
    AddressApply apply = AddressApply::immediately;
    std::uint8_t written = 0;               // the slave address the register holds
    std::optional<std::uint16_t> reported;  // what it reads as, when not `written`
  };

  mutable std::mutex mutex_;
  std::uint8_t address_;
  std::optional<AddressRegister> address_register_;
  std::map<std::uint16_t, std::uint16_t> holding_;
  std::map<std::uint16_t, std::uint16_t> input_;
  std::size_t silent_ = 0;
  std::size_t corrupt_crc_ = 0;
  Pending<std::uint8_t> address_override_;
  Pending<std::uint8_t> function_override_;
  Pending<std::uint8_t> byte_count_override_;
  Pending<std::uint8_t> exception_;
  Pending<std::chrono::milliseconds> late_;
  Pending<std::size_t> truncated_;
  Pending<Pieces> pieces_;
  std::function<bool()> release_;
  std::vector<std::vector<std::uint8_t>> frames_;
  std::vector<FrameTimes> times_;

  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace phm::sensor_io::testing
