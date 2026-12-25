// SPDX-License-Identifier: Apache-2.0
#include "phm/sensor_io/sensor_bus.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "address_change.hpp"
#include "decode.hpp"
#include "modbus_rtu_port.hpp"
#include "port_resolution.hpp"

namespace phm::sensor_io {

namespace {

Quality quality_of(Fault fault) noexcept {
  switch (fault) {
    case Fault::none:
      return Quality::ok;
    case Fault::no_reply:
    case Fault::io_error:
      return Quality::timeout;
    case Fault::crc_mismatch:
    case Fault::malformed_reply:
    case Fault::exception_response:
      break;
  }
  return Quality::crc_error;
}

}  // namespace

struct SensorBus::Impl {
 private:
  friend class SensorBus;

  // One serial line and the lock that keeps one request outstanding on it.
  struct Port {
    explicit Port(const PortConfig& settings) : config(settings), line(settings) {}

   private:
    friend struct Impl;
    friend class SensorBus;

    std::mutex mutex;
    const PortConfig& config;
    detail::ModbusRtuPort line;
    std::optional<detail::DeviceIdentity> node;  // set only while the line is open
  };

  // Where a point is read from, worked out once in create(). The pointers stay
  // valid: `config` and `ports` do not change after create().
  struct PointEntry {
    const PointConfig* point = nullptr;
    Port* port = nullptr;
    std::uint16_t first = 0;
    std::uint16_t count = 0;
  };

  // Opens the node the port's link points at now. Called with the port mutex
  // held. Its line is reserved first, so no other port can open the same line
  // through another path. The line mutex covers only the set of reserved lines,
  // never a filesystem or device call: a device that is slow to open or close delays no
  // other port.
  bool open_port(Port& port) {
    const auto path = detail::resolve_device(port.config);
    const auto node = path ? detail::device_identity(*path) : std::nullopt;
    if (!node) {
      return false;
    }
    {
      const std::scoped_lock lock(open_lines_mutex);
      if (!open_lines.insert(node->line()).second) {
        return false;
      }
    }
    if (!port.line.open(*node)) {
      release_line(node->line());
      return false;
    }
    port.node = node;
    return true;
  }

  void close_port(Port& port) {
    assert(port.node);
    port.line.close();  // the line stays reserved until the device is closed
    release_line(port.node->line());
    port.node.reset();
  }

  void release_line(const detail::LineIdentity& line) {
    const std::scoped_lock lock(open_lines_mutex);
    open_lines.erase(line);
  }

  BusConfig config;
  std::mutex open_lines_mutex;
  std::set<detail::LineIdentity> open_lines;
  std::vector<std::unique_ptr<Port>> ports;  // in the order of config.ports
  std::map<std::string, PointEntry, std::less<>> points;
};

SensorBus::SensorBus(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
SensorBus::SensorBus(SensorBus&& other) noexcept = default;
SensorBus& SensorBus::operator=(SensorBus&& other) noexcept = default;
SensorBus::~SensorBus() = default;

Result<SensorBus, ConfigError> SensorBus::create(BusConfig config) {
  if (std::optional<ConfigError> error = validate(config)) {
    return Unexpected<ConfigError>{std::move(*error)};
  }
  std::map<detail::LineIdentity, std::size_t> resolved_lines;
  std::size_t index = 0;
  for (const PortConfig& port : config.ports) {
    const auto path = detail::resolve_device(port);
    const auto node = path ? detail::device_identity(*path) : std::nullopt;
    if (node) {
      const auto [first, inserted] = resolved_lines.emplace(node->line(), index);
      if (!inserted) {
        return Unexpected<ConfigError>{ConfigError{
            .pointer = "/ports/" + std::to_string(index) + "/device",
            .message = "resolves to the same device node as /ports/" +
                       std::to_string(first->second) + "/device: " + path->string(),
        }};
      }
    }
    ++index;
  }

  auto impl = std::make_unique<Impl>();
  impl->config = std::move(config);

  std::map<std::string_view, Impl::Port*> ports_by_name;
  for (const PortConfig& port : impl->config.ports) {
    const auto& added = impl->ports.emplace_back(std::make_unique<Impl::Port>(port));
    ports_by_name.emplace(port.name, added.get());
  }
  for (const PointConfig& point : impl->config.points) {
    const detail::RegisterSpan span = detail::register_span(point.values);
    impl->points.emplace(point.name,
                         Impl::PointEntry{
                             .point = &point,
                             .port = ports_by_name.at(point.port),
                             .first = static_cast<std::uint16_t>(span.first),
                             .count = static_cast<std::uint16_t>(detail::register_count(span)),
                         });
  }
  return SensorBus(std::move(impl));
}

Result<PointReading, ReadError> SensorBus::read(std::string_view point) {
  assert(impl_ != nullptr && "read() on a moved-from SensorBus");
  const auto found = impl_->points.find(point);
  if (found == impl_->points.end()) {
    return Unexpected<ReadError>{ReadError::unknown_point};
  }
  const Impl::PointEntry& entry = found->second;
  const PointConfig& config = *entry.point;
  Impl::Port& port = *entry.port;

  detail::Exchange exchange;
  {
    const std::scoped_lock lock(port.mutex);
    if (port.node || impl_->open_port(port)) {
      exchange =
          port.line.read_registers(config.slave_address, config.function, entry.first, entry.count);
      if (exchange.fault == Fault::io_error) {
        impl_->close_port(port);
      }
    } else {
      exchange.fault = Fault::io_error;
    }
  }

  PointReading reading;
  reading.point = config.name;
  reading.quality = quality_of(exchange.fault);
  reading.fault = exchange.fault;
  reading.exception_code = exchange.exception_code;
  reading.attempts = exchange.attempts;
  reading.values.reserve(config.values.size());
  const std::span<const std::uint16_t> words(exchange.words);
  for (const ValueConfig& value : config.values) {
    ValueReading value_reading{.name = value.name, .raw = {}, .value = {}, .unit = value.unit};
    if (exchange.fault == Fault::none) {
      const auto raw =
          words.subspan(value.register_address - entry.first, detail::register_count(value.type));
      value_reading.raw.assign(raw.begin(), raw.end());
      value_reading.value = detail::decode(value, raw);
      if (!value_reading.value) {
        reading.quality = Quality::out_of_range;
      }
    }
    reading.values.push_back(std::move(value_reading));
  }
  return reading;
}

Result<AddressWriteOutcome, AddressChangeError> SensorBus::write_address(
    const AddressChange& change) {
  assert(impl_ != nullptr && "write_address() on a moved-from SensorBus");
  const std::vector<PortConfig>& configs = impl_->config.ports;
  const auto found = std::ranges::find(configs, change.port, &PortConfig::name);
  if (found == configs.end()) {
    return Unexpected<AddressChangeError>{AddressChangeError::unknown_port};
  }
  if (const std::optional<AddressChangeError> error = detail::check_addresses(change)) {
    return Unexpected<AddressChangeError>{*error};
  }
  Impl::Port& port = *impl_->ports.at(static_cast<std::size_t>(found - configs.begin()));
  const std::scoped_lock lock(port.mutex);  // for the write and the read-back
  if (!port.node && !impl_->open_port(port)) {
    return AddressWriteOutcome{.result = AddressWriteResult::write_failed,
                               .fault = Fault::io_error,
                               .exception_code = {},
                               .read_back = {}};
  }
  const AddressWriteOutcome outcome = detail::write_address(port.line, change);
  if (outcome.fault == Fault::io_error) {  // of the write or of the read-back
    impl_->close_port(port);
  }
  return outcome;
}

const BusConfig& SensorBus::config() const noexcept {
  assert(impl_ != nullptr && "config() on a moved-from SensorBus");
  return impl_->config;
}

}  // namespace phm::sensor_io
