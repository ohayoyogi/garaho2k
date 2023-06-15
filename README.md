# wroomd

Wroomd is a mobile modem manager daemon written in Rust.

Unlike ModemManager, it supports multi-SIM devices by design, as its D-Bus API is centered around SIM slots and not modem devices.

Currently, wroomd only supports Qualcomm SoCs with QRTR and has the following features:
 - SIM management and unlocking
 - Voice call management (not linked to audio stack yet, would require another daemon)
 - Experimental mobile network management, no way to stop the network and no autoconnect; IP exposed via D-Bus without an interface name and not automatically configured

## Repository structure

The wroomd project consists of multiple crates, all located in this repository:
 - `qmi/`: Pure functions needed for constructing and parsing QMI messages, and nothing else
 - `qmi-macros/`: Derive macros for defining QMI structures and messages
 - `qrtr/`: Rust interface for QRTR sockets, based on tokio. Contains nothing related to the QMI protocol
 - `wroomd/`: The daemon itself

The daemon consists of a D-Bus interface implementation (`wroomd/src/dbus.rs`), a device abstraction layer (`wroomd/src/devices/`) and multiple event loops managing events, actions and the state of devices (`wroomd/src/state.rs`, `wroomd/src/context.rs`).

Each device type has:
 - its own part of the state
 - one or more modules in `wroomd/src/devices/`, which:
   - establish a connection to the device
   - process incoming messages from the device
   - convert wroomd's actions into outgoing messages

Only one device type is currently implemented, so the infrastructure for supporting multiple devices is still missing a few things, although it has improved since the first commit.
