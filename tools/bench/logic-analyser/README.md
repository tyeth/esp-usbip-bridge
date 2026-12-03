# Logic analyser bench scripts (S31 / P4 virtual "ESP Perfetto Logic Analyzer")

Run these on a Linux usbip client: WSL Ubuntu as root, from the copies in `/root/la_test`.

- `reattach.sh [bridge] [busid]`: detaches the vhci ports, then attaches the analyser (busid 2-1).
- `sump_cap.py PORT RATE SAMPLES`: one raw SUMP capture, with a D3 edge, duty and frequency summary.
- `sump_dump.py PORT RATE SAMPLES OUT`: one raw capture. Reports:
  - throughput;
  - D3 run lengths and odd runs (the odd-run check assumes 1 MHz);
  - zero-byte runs;
  - 0x55 sentinel runs.
- `matrix.sh`, `matrix2.sh`, `rates.sh`: size and rate matrices. `rates.sh` also tails the bridge log, which needs a debug build with `log_server_start()` enabled.
- `logtail.py HOST SECS OUT`: tails the bridge's TCP log server on port 1514 (debug builds only).
- `drain.py PORT`: reads out a capture that a host abandoned mid-stream.
- `test_s31_logic_pwm.py`: pytest. Run it with `PYTHONPATH=<hil-power-bridge>`. It uses hil-power-bridge's `esp_usbip_bridge` probe.
  - It first gates on the probe's capability: 100 kHz at 4x oversampling, 0.5% duty.
  - It then measures A0 (D3) without knowing the signal.
  - Environment variables: `S31_BRIDGE`, `DUT_PIN`, `PROBE_CHANNEL`, `PROBE_TIMEOUT_S`, `PROBE_DEPTH`.
