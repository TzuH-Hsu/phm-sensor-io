# Simulator

`phm_sensor_io_simulator` serves simulated Modbus RTU slaves on a
pseudo-terminal, so an application that uses this library can be tested as a
separate process without hardware. It runs on Linux and macOS, needs no root,
and is test code: it is never installed.

## Building it

It is built together with the unit tests, as
`build/<preset>/tests/simulator/phm_sensor_io_simulator`. A project that builds
this library from source (`add_subdirectory()` or `FetchContent`) sets
`PHM_SENSOR_IO_BUILD_SIMULATOR=ON` before adding it and uses the target
`phm_sensor_io::simulator`, for example as
`$<TARGET_FILE:phm_sensor_io::simulator>` in a test.

## Running it

```text
phm_sensor_io_simulator --scenario <file> [--link <path>]
```

Once it serves, it prints one line on standard output, `ready <device>`, where
`<device>` is the path of the serial device to open. No request is answered
before that line. `--link` also creates a symbolic link to the device at
`<path>`, so that a configuration can name a fixed path. A symbolic link
already at that path is replaced; anything else there is an error.

It runs until it receives `SIGTERM` or `SIGINT`, then removes the link and
exits with status 0. It exits with status 1 when it cannot serve, with a
message on standard error, and with status 2 on a usage error.

A pseudo-terminal has no line speed, parity or stop bits: the application's
serial settings are accepted but change nothing.

## Scenario file

A JSON document. An unknown key is an error, and the message names the failing
element by its JSON Pointer, for example `/slaves/0/address`.

```json
{
  "format_version": 1,
  "slaves": [
    {
      "address": 1,
      "input_registers": [{ "register": 16, "words": [250, 65336] }]
    },
    {
      "address": 2,
      "input_registers": [{ "register": 16, "words": [500] }],
      "holding_registers": [{ "register": 0, "words": [7, 8] }]
    }
  ]
}
```

| Key | Meaning |
| --- | --- |
| `format_version` | Required; `1` |
| `slaves` | Required; the slaves on the line, at least one |
| `slaves[].address` | Required; 1 to 247, each used once |
| `slaves[].holding_registers` | Optional; blocks read with function `0x03` |
| `slaves[].input_registers` | Optional; blocks read with function `0x04` |
| `register` | Required; address of the block's first register, 0 to 65535, as sent on the wire |
| `words` | Required; the raw 16-bit words from there on, each 0 to 65535 (a negative value is its two's complement) |

A register is set at most once per table. All slaves share one line, and each
answers only requests addressed to it; a request for an address that is not
listed gets no reply. A read that includes a register that is not set gets
exception `0x02`. A request of eight bytes with a function other than `0x03`
and `0x04` gets exception `0x01`; a longer request, such as `0x10`, gets no
reply. The values do not change while it runs.

The simulator keeps every request it has received, so its memory grows while it
runs; it is meant for test runs, not for long-running service.
