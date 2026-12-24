// SPDX-License-Identifier: Apache-2.0
//
// The standalone simulator, run as a separate process: SensorBus reads it
// through its device path, and its ready line, signals, symlink and scenario
// errors are checked from outside.
#include <fcntl.h>
#include <gtest/gtest.h>
#include <poll.h>
#include <signal.h>  // NOLINT(modernize-deprecated-headers): kill() is POSIX
#include <spawn.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fixtures.hpp"
#include "phm/sensor_io/sensor_bus.hpp"
#include "simulated_slave.hpp"

extern char** environ;  // NOLINT: POSIX declares it in no header

namespace sio = phm::sensor_io;
namespace fs = std::filesystem;
using sio::testing::crc16_modbus;
using sio::testing::fixture_path;

namespace {

constexpr std::chrono::seconds kPatience{10};

// A directory of this test's own, removed with everything in it.
class TempDir {
 public:
  TempDir() {
    std::string name = (fs::temp_directory_path() / "phm-sim-XXXXXX").string();
    if (mkdtemp(name.data()) == nullptr) {
      throw std::runtime_error("mkdtemp");
    }
    path_ = name;
  }
  ~TempDir() { fs::remove_all(path_); }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  TempDir(TempDir&&) = delete;
  TempDir& operator=(TempDir&&) = delete;

  [[nodiscard]] fs::path operator/(const char* name) const { return path_ / name; }

 private:
  fs::path path_;
};

// The simulator process, with its standard output and standard error on pipes.
class Simulator {
 public:
  explicit Simulator(std::vector<std::string> arguments) {
    std::array<int, 2> out{};
    std::array<int, 2> err{};
    if (pipe(out.data()) != 0 || pipe(err.data()) != 0) {
      throw std::runtime_error("pipe");
    }
    posix_spawn_file_actions_t actions{};
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, out.at(1), STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, err.at(1), STDERR_FILENO);
    for (const int fd : {out.at(0), out.at(1), err.at(0), err.at(1)}) {
      posix_spawn_file_actions_addclose(&actions, fd);
    }
    arguments.insert(arguments.begin(), PHM_SENSOR_IO_SIMULATOR);
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (std::string& argument : arguments) {
      argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    const int spawned = posix_spawn(&pid_, argv.front(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(out.at(1));
    close(err.at(1));
    out_ = out.at(0);
    err_ = err.at(0);
    if (spawned != 0) {
      throw std::runtime_error("posix_spawn");
    }
  }
  ~Simulator() {
    if (pid_ > 0) {
      kill(pid_, SIGKILL);
      waitpid(pid_, nullptr, 0);
    }
    close(out_);
    close(err_);
  }
  Simulator(const Simulator&) = delete;
  Simulator& operator=(const Simulator&) = delete;
  Simulator(Simulator&&) = delete;
  Simulator& operator=(Simulator&&) = delete;

  // The device path of the ready line; empty when the process ends without one.
  [[nodiscard]] std::string device() const {
    const std::string line = read_line(out_);
    const std::string prefix = "ready ";
    return line.starts_with(prefix) ? line.substr(prefix.size()) : std::string{};
  }
  // Whether standard output holds something to read now.
  [[nodiscard]] bool has_output() const {
    pollfd poll_fd{.fd = out_, .events = POLLIN, .revents = 0};
    return poll(&poll_fd, 1, 0) == 1;
  }
  void signal(int number) const { kill(pid_, number); }
  // The exit status; -1 when it does not end in time or is ended by a signal.
  [[nodiscard]] int wait() {
    const auto deadline = std::chrono::steady_clock::now() + kPatience;
    int status = 0;
    while (std::chrono::steady_clock::now() < deadline) {
      if (waitpid(pid_, &status, WNOHANG) == pid_) {
        pid_ = -1;
        return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return -1;
  }
  // Standard error up to its end; a process still running is killed first, so
  // that the end comes.
  [[nodiscard]] std::string error_text() {
    if (pid_ > 0) {
      kill(pid_, SIGKILL);
      waitpid(pid_, nullptr, 0);
      pid_ = -1;
    }
    std::string text;
    std::array<char, 512> buffer{};
    for (;;) {
      const ssize_t length = read(err_, buffer.data(), buffer.size());
      if (length <= 0) {
        return text;
      }
      text.append(buffer.data(), static_cast<std::size_t>(length));
    }
  }

 private:
  static std::string read_line(int fd) {
    std::string line;
    for (;;) {
      pollfd poll_fd{.fd = fd, .events = POLLIN, .revents = 0};
      char next = 0;
      if (poll(&poll_fd, 1, static_cast<int>(std::chrono::milliseconds(kPatience).count())) != 1 ||
          read(fd, &next, 1) != 1 || next == '\n') {
        return line;
      }
      line += next;
    }
  }

  pid_t pid_ = -1;
  int out_ = -1;
  int err_ = -1;
};

std::string two_slaves() { return fixture_path("simulator/two_slaves.json").string(); }

sio::PointConfig point(const std::string& name, std::uint8_t address, sio::ReadFunction function,
                       std::uint16_t first_register) {
  sio::PointConfig config;
  config.name = name;
  config.port = "line-a";
  config.slave_address = address;
  config.function = function;
  sio::ValueConfig value;
  value.name = "value";
  value.register_address = first_register;
  config.values = {value};
  return config;
}

double value_of(sio::SensorBus& bus, const char* name) {
  const auto reading = bus.read(name);
  if (!reading || reading->quality != sio::Quality::ok) {
    ADD_FAILURE() << name << " was not read";
    return -1;
  }
  return reading->values.at(0).value.value_or(-1);
}

TEST(SimulatorTest, SensorBusReadsSeveralSlavesOfOneProcess) {
  Simulator simulator({"--scenario", two_slaves()});
  const std::string device = simulator.device();
  ASSERT_FALSE(device.empty()) << simulator.error_text();

  sio::BusConfig config;
  sio::PortConfig port;
  port.name = "line-a";
  port.device = device;
  port.transaction.response_timeout = std::chrono::milliseconds{200};
  config.ports.push_back(port);
  using Function = sio::ReadFunction;
  config.points = {point("first", 1, Function::read_input_registers, 16),
                   point("second", 2, Function::read_input_registers, 16),
                   point("held", 2, Function::read_holding_registers, 1),
                   point("absent", 3, Function::read_input_registers, 16)};
  auto bus = sio::SensorBus::create(config);
  ASSERT_TRUE(bus) << bus.error().message;

  EXPECT_EQ(value_of(*bus, "first"), 250);
  EXPECT_EQ(value_of(*bus, "second"), 500);
  EXPECT_EQ(value_of(*bus, "held"), 8);
  const auto absent = bus->read("absent");
  ASSERT_TRUE(absent);
  EXPECT_EQ(absent->quality, sio::Quality::timeout);
}

// A client that knows the path in advance sends a request as soon as the path
// exists; when the reply arrives, the ready line is already there.
TEST(SimulatorTest, ReadyLineIsPrintedBeforeTheFirstReply) {
  const TempDir dir;
  const fs::path link = dir / "bus";
  const Simulator simulator({"--scenario", two_slaves(), "--link", link.string()});

  const auto deadline = std::chrono::steady_clock::now() + kPatience;
  while (!fs::exists(link) && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::yield();
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
  const int fd = open(link.c_str(), O_RDWR | O_NOCTTY);
  ASSERT_NE(fd, -1);
  termios settings{};
  tcgetattr(fd, &settings);
  cfmakeraw(&settings);
  tcsetattr(fd, TCSANOW, &settings);
  std::array<std::uint8_t, 8> request{1, 0x04, 0, 16, 0, 1, 0, 0};
  const std::uint16_t crc = crc16_modbus(std::span(request).first(6));
  request.at(6) = static_cast<std::uint8_t>(crc & 0xFFU);
  request.at(7) = static_cast<std::uint8_t>(crc >> 8U);
  ASSERT_EQ(write(fd, request.data(), request.size()), 8);
  pollfd poll_fd{.fd = fd, .events = POLLIN, .revents = 0};
  const int replied = poll(&poll_fd, 1, 5000);
  const bool printed = simulator.has_output();
  close(fd);

  EXPECT_EQ(replied, 1);
  EXPECT_TRUE(printed);
  EXPECT_FALSE(simulator.device().empty());
}

TEST(SimulatorTest, SigtermAndSigintExitZeroAndRemoveTheLink) {
  for (const int number : {SIGTERM, SIGINT}) {
    const TempDir dir;
    const fs::path link = dir / "bus";
    Simulator simulator({"--scenario", two_slaves(), "--link", link.string()});
    const std::string device = simulator.device();
    ASSERT_FALSE(device.empty()) << simulator.error_text();
    EXPECT_EQ(fs::read_symlink(link), fs::path(device));

    simulator.signal(number);

    EXPECT_EQ(simulator.wait(), 0) << "signal " << number;
    EXPECT_FALSE(fs::is_symlink(link)) << "signal " << number;
  }
}

// A client that reads no reply fills the line; the signal still ends the process.
TEST(SimulatorTest, SigtermEndsItWhileNobodyReadsTheReplies) {
  const TempDir dir;
  const fs::path scenario = dir / "scenario.json";
  std::string words = "0";
  for (int i = 1; i < 125; ++i) {
    words += ",0";
  }
  std::ofstream(scenario) << R"({"format_version": 1, "slaves": [{"address": 1,
      "input_registers": [{"register": 0, "words": [)"
                          << words << "]}]}]}";
  Simulator simulator({"--scenario", scenario.string()});
  const std::string device = simulator.device();
  ASSERT_FALSE(device.empty()) << simulator.error_text();
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
  const int fd = open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  ASSERT_NE(fd, -1);
  termios settings{};
  tcgetattr(fd, &settings);
  cfmakeraw(&settings);
  tcsetattr(fd, TCSANOW, &settings);
  std::array<std::uint8_t, 8> request{1, 0x04, 0, 0, 0, 125, 0, 0};
  const std::uint16_t crc = crc16_modbus(std::span(request).first(6));
  request.at(6) = static_cast<std::uint8_t>(crc & 0xFFU);
  request.at(7) = static_cast<std::uint8_t>(crc >> 8U);
  // 255 bytes of reply each: far more than a pseudo-terminal holds.
  for (int i = 0; i < 500; ++i) {
    static_cast<void>(write(fd, request.data(), request.size()));
    std::this_thread::sleep_for(std::chrono::milliseconds{1});
  }

  simulator.signal(SIGTERM);

  EXPECT_EQ(simulator.wait(), 0);
  close(fd);
}

TEST(SimulatorTest, ReplacesALinkLeftBehind) {
  const TempDir dir;
  const fs::path link = dir / "bus";
  fs::create_symlink(dir / "gone", link);
  Simulator simulator({"--scenario", two_slaves(), "--link", link.string()});

  const std::string device = simulator.device();

  ASSERT_FALSE(device.empty()) << simulator.error_text();
  EXPECT_EQ(fs::read_symlink(link), fs::path(device));
}

TEST(SimulatorTest, LeavesAFileAtTheLinkPathAlone) {
  const TempDir dir;
  const fs::path link = dir / "bus";
  std::ofstream(link) << "keep";
  Simulator simulator({"--scenario", two_slaves(), "--link", link.string()});

  EXPECT_EQ(simulator.wait(), 1);
  EXPECT_NE(simulator.error_text().find("is not a symbolic link"), std::string::npos);
  EXPECT_EQ(fs::file_size(link), 4U);
}

TEST(SimulatorTest, UsageErrorsExitTwo) {
  const std::vector<std::vector<std::string>> cases{
      {}, {"--scenario"}, {"--link", "x"}, {"--scenario", two_slaves(), "--other", "x"}};
  for (const auto& arguments : cases) {
    Simulator simulator(arguments);
    EXPECT_EQ(simulator.wait(), 2);
    EXPECT_NE(simulator.error_text().find("usage:"), std::string::npos);
  }
}

TEST(SimulatorTest, InvalidScenarioNamesTheFailingKey) {
  const std::vector<std::pair<std::string, std::string>> cases{
      {"not json", "not valid JSON"},
      {"[]", "must be an object"},
      {R"({"slaves": []})", "/format_version"},
      {R"({"format_version": 2, "slaves": [{"address": 1}]})", "/format_version"},
      {R"({"format_version": 1})", "/slaves"},
      {R"({"format_version": 1, "slaves": []})", "/slaves"},
      {R"({"format_version": 1, "slaves": [{"address": 1}], "extra": 1})", "/extra"},
      {R"({"format_version": 1, "slaves": [{}]})", "/slaves/0/address"},
      {R"({"format_version": 1, "slaves": [{"address": 1}], "a/b~c": 1})", "/a~1b~0c"},
      {R"({"format_version": 1, "slaves": [{"address": 0}]})", "/slaves/0/address"},
      {R"({"format_version": 1, "slaves": [{"address": 248}]})", "/slaves/0/address"},
      {R"({"format_version": 1, "slaves": [{"address": 1.0}]})", "/slaves/0/address"},
      {R"({"format_version": 1, "slaves": [{"address": 1}, {"address": 1}]})", "/slaves/1/address"},
      {R"({"format_version": 1, "slaves": [{"address": 1, "faults": []}]})", "/slaves/0/faults"},
      {R"({"format_version": 1, "slaves": [{"address": 1, "input_registers": {}}]})",
       "/slaves/0/input_registers"},
      {R"({"format_version": 1, "slaves": [{"address": 1,
           "input_registers": [{"words": [1]}]}]})",
       "/slaves/0/input_registers/0/register"},
      {R"({"format_version": 1, "slaves": [{"address": 1,
           "input_registers": [{"register": 0, "words": []}]}]})",
       "/slaves/0/input_registers/0/words"},
      {R"({"format_version": 1, "slaves": [{"address": 1,
           "input_registers": [{"register": 0, "words": [65536]}]}]})",
       "/slaves/0/input_registers/0/words/0"},
      {R"({"format_version": 1, "slaves": [{"address": 1,
           "input_registers": [{"register": 0, "words": [-1]}]}]})",
       "/slaves/0/input_registers/0/words/0"},
      {R"({"format_version": 1, "slaves": [{"address": 1,
           "holding_registers": [{"register": 65535, "words": [1, 2]}]}]})",
       "/slaves/0/holding_registers/0/words"},
      {R"({"format_version": 1, "slaves": [{"address": 1, "holding_registers": [
           {"register": 4, "words": [1, 2]}, {"register": 5, "words": [3]}]}]})",
       "/slaves/0/holding_registers/1"},
  };
  const TempDir dir;
  const fs::path file = dir / "scenario.json";
  for (const auto& [text, expected] : cases) {
    std::ofstream(file, std::ios::trunc) << text;
    Simulator simulator({"--scenario", file.string()});
    EXPECT_EQ(simulator.wait(), 1) << text;
    const std::string error = simulator.error_text();
    EXPECT_NE(error.find(expected), std::string::npos) << text << "\n" << error;
  }
}

TEST(SimulatorTest, MissingScenarioFileExitsOne) {
  const TempDir dir;
  Simulator simulator({"--scenario", (dir / "none.json").string()});

  EXPECT_EQ(simulator.wait(), 1);
  EXPECT_NE(simulator.error_text().find("cannot open"), std::string::npos);
}

}  // namespace
