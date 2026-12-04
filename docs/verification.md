# Verification and release limits

**Baseline:** stage results through `v0.8`. Stage 9 repeated the Matter, Zephyr, ESP-IDF BLE, and local controller tests. The project owner accepted the earlier hardware trials for the remaining variants. The first GitHub Actions run passed the host tests and all firmware builds except Matter. The user confirmed that all jobs passed on a subsequent run after the Matter host dependency fix.

| Variant | Hardware evidence from the stages | Stage 9 disposition |
| --- | --- | --- |
| ESP-IDF peripheral labs | UART boot and reset reason, JTAG breakpoint, GPIO, DS18B20 and LPS25HB observed | Earlier hardware evidence accepted. Photoresistor ADC validation remains open. |
| ESP-IDF local controller | AUTO/MANUAL, hysteresis, button, sensor-loss safe output and recovery observed. RTOS exercises run separately. | Passed on ESP-IDF v5.5.6. Local control, safe LED shutdown on DQ loss, sample recovery, and return to AUTO were confirmed. |
| ESP-IDF custom BLE | Android discovery, read/write/notify, encrypted reconnect and invalid command handling observed | Passed on ESP-IDF v5.5.6 BLE comparison. The user confirmed temperature read, ON/OFF with matching notification, and a second command after reconnect. |
| ESP-IDF Wi-Fi/MQTT | BLE provisioning, MQTT over TLS, broker and Wi-Fi recovery, invalid commands and retained message rejection observed | Earlier hardware evidence accepted. No separate stage 9 rerun. |
| ESP-IDF Thread CLI | Join, IPv6 ping through OTBR, routing interruption and recovery observed | Earlier hardware evidence accepted. No separate stage 9 rerun. |
| Matter over Thread | HA commissioning, LED/local feedback, temperature and pressure, reboot, network recovery and recommissioning observed | Passed after the source split. Restored the Thread dataset on OTBR, commissioned the C6 again, and confirmed temperature, pressure, LED control and feedback, and Identify in Home Assistant. |
| Zigbee | Join/interview, reporting of temperature and pressure, LED/local feedback, reboot and rejoin observed | Earlier hardware evidence accepted. No separate stage 9 rerun. |
| Zephyr | GPIO, DS18B20, local controller, encrypted BLE and native USB-JTAG observed | Passed on the comparison profile. The user confirmed DS18B20, local button and LED, a BLE command with matching notification, and a second command after reconnect. |

## Automated checks

| Check | Evidence | Scope |
| --- | --- | --- |
| Portable C controller | Five groups passed with host GCC, including a rerun during the stage 9 review | Logic and state transitions with no board or RTOS |
| Zephyr Ztest/Twister | Six cases passed on `native_sim/native/64` during stage 8 and again during the stage 9 review | Shared rules and Zephyr queue/runtime behavior with a simulated output |
| Clean-checkout builds | ESP-IDF profiles, Thread, Zigbee, Matter, and Zephyr passed on the stage-9-ci branch after the Matter bootstrap fix, as confirmed by the user. | Compilation and linkage |

## Limitations

- Each firmware image is a separate application. The same ESP32-C6 and PMG24
  were reused across the labs, with separate Thread and Zigbee gateway setups.
- The standalone Thread CLI requires manual start after reboot. The lab tests
  used a saved dataset without exposing it in the repository.
- Matter uses development attestation credentials. No certification is claimed.
- Zigbee2MQTT uses the supplied converter for discovery and reporting of this
  prototype's capabilities. The gateway image and converter are separate
  dependencies of the Home Assistant path.
- BLE tests used one Android client. Just Works lacks authenticated protection
  against an active intermediary. Full phone-to-device-to-phone latency was
  not compared across the two stacks.
- ADC hardware validation and a raw ATT write to the read-only state
  characteristic remain open. No accelerometer integration is claimed.
