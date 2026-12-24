// SPDX-License-Identifier: Apache-2.0
//
// The standalone Modbus RTU simulator (docs/simulator.md): serves the slaves of
// a scenario file on a pseudo-terminal until SIGTERM or SIGINT.
//
// Exit status: 0 after a signal, 1 when it cannot serve, 2 on a usage error.
#include <signal.h>  // NOLINT(modernize-deprecated-headers): sigset_t is POSIX
#include <unistd.h>

#include <atomic>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "scenario.hpp"
#include "simulated_slave.hpp"

namespace {

namespace fs = std::filesystem;
using phm::sensor_io::simulator::Scenario;
using phm::sensor_io::testing::SimulatedSlave;

struct Arguments {
  fs::path scenario;
  std::optional<fs::path> link;
};

std::optional<Arguments> parse_arguments(std::span<char* const> words) {
  const std::vector<std::string_view> all(words.begin(), words.end());
  Arguments arguments;
  for (std::size_t i = 0; i + 1 < all.size(); i += 2) {
    const std::string_view option = all.at(i);
    if (option == "--scenario") {
      arguments.scenario = all.at(i + 1);
    } else if (option == "--link") {
      arguments.link = all.at(i + 1);
    } else {
      return std::nullopt;
    }
  }
  if (words.size() % 2 != 0 || arguments.scenario.empty()) {
    return std::nullopt;
  }
  return arguments;
}

Scenario load(const fs::path& file) {
  const std::ifstream in(file, std::ios::binary);
  if (!in) {
    throw std::runtime_error(file.string() + ": cannot open");
  }
  std::ostringstream text;
  text << in.rdbuf();
  try {
    return phm::sensor_io::simulator::parse_scenario(text.str());
  } catch (const std::runtime_error& error) {
    throw std::runtime_error(file.string() + ": " + error.what());
  }
}

// A symbolic link to the device, removed again unless something else has
// replaced it meanwhile. A link already there, such as one a killed run left,
// is replaced; anything else is left alone.
class Link {
 public:
  Link(fs::path path, fs::path target) : path_(std::move(path)), target_(std::move(target)) {
    const fs::file_status status = fs::symlink_status(path_);
    if (fs::is_symlink(status)) {
      fs::remove(path_);
    } else if (fs::exists(status)) {
      throw std::runtime_error(path_.string() + " exists and is not a symbolic link");
    }
    fs::create_symlink(target_, path_);
  }
  ~Link() {
    std::error_code error;
    if (fs::read_symlink(path_, error) == target_) {
      fs::remove(path_, error);
    }
  }
  Link(const Link&) = delete;
  Link& operator=(const Link&) = delete;
  Link(Link&&) = delete;
  Link& operator=(Link&&) = delete;

 private:
  fs::path path_;
  fs::path target_;
};

void serve(const Arguments& arguments, const sigset_t& stop_signals) {
  const Scenario scenario = load(arguments.scenario);

  std::atomic<bool> announced{false};
  // The first slave is the one the constructor creates.
  SimulatedSlave line(scenario.slaves.front().address);
  // No reply leaves before the ready line.
  line.hold_replies_until([&announced] { return announced.load(); });
  for (const auto& slave : scenario.slaves) {
    const bool first = &slave == &scenario.slaves.front();
    if (!first) {
      line.add_slave(slave.address);
    }
    for (const auto& block : slave.holding) {
      if (first) {
        line.set_holding_registers(block.first, block.words);
      } else {
        line.set_holding_registers(slave.address, block.first, block.words);
      }
    }
    for (const auto& block : slave.input) {
      if (first) {
        line.set_input_registers(block.first, block.words);
      } else {
        line.set_input_registers(slave.address, block.first, block.words);
      }
    }
  }

  std::optional<Link> link;
  if (arguments.link) {
    link.emplace(*arguments.link, line.device());
  }
  std::cout << "ready " << line.device().string() << std::endl;  // NOLINT(performance-avoid-endl)
  if (!std::cout) {
    throw std::runtime_error("cannot write the ready line");
  }
  announced = true;

  int received = 0;
  sigwait(&stop_signals, &received);
  // `line` is destroyed before `announced`; a reply still held is let go by the
  // destructor.
}

}  // namespace

int main(int argc, char** argv) {
  const auto arguments =
      parse_arguments(std::span(argv, static_cast<std::size_t>(argc)).subspan(1));
  if (!arguments) {
    std::cerr << "usage: phm_sensor_io_simulator --scenario <file> [--link <path>]\n";
    return 2;
  }

  // Blocked before the serving thread starts, so that only sigwait() takes
  // them; the default actions, because a shell starts a background job with
  // SIGINT ignored.
  sigset_t stop_signals;
  sigemptyset(&stop_signals);
  sigaddset(&stop_signals, SIGTERM);
  sigaddset(&stop_signals, SIGINT);
  pthread_sigmask(SIG_BLOCK, &stop_signals, nullptr);
  static_cast<void>(signal(SIGTERM, SIG_DFL));
  static_cast<void>(signal(SIGINT, SIG_DFL));
  // A reader that has gone away is an error to report, not a reason to be
  // killed with the link left behind.
  static_cast<void>(signal(SIGPIPE, SIG_IGN));

  try {
    serve(*arguments, stop_signals);
  } catch (const std::exception& error) {
    std::cerr << "phm_sensor_io_simulator: " << error.what() << '\n';
    return 1;
  }
  return 0;
}
