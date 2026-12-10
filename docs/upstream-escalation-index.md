# Upstream escalation index

What the S31 bridge stack still has to send upstream, or is waiting on upstream for. This replaces old tyeth-ai-assisted/esp-usbip-bridge#38 (WO-B5). Status as of 2026-12-10.

**Nothing here has been filed upstream by this document.**
- Every row that writes to espressif/*, adafruit/*, hathach/* or the Linux kernel lists needs the user's approval, or is the user's own action.
- "Owner" is who has to act next.

## Linux kernel (USB/IP client)

| # | Item | Where it is | Status | Owner / next step |
|---|---|---|---|---|
| K1 | usbip tools (`libsrc/vhci_driver.c`, +21/-7): a vhci port record that outlives its sysfs device (for example after an attach fails halfway) makes every usbip command fail with the misleading `open vhci_driver (is vhci_hcd loaded?)`. The patch reports the stale record and carries on, so listing works and `usbip detach -p <port>` can clear it. It also replaces `BUG()` on a malformed status row with an error | tyeth-ai-assisted/usbip-utils `master` `105d830`, `upstream/0001-usbip-tools-tolerate-stale-vhci-port-records-when-op.patch`; recipients and commands in `upstream/SEND-NOW.txt` and `upstream/SUBMITTING.md` | **Staged, not sent.** Applies cleanly to usb-next (checked 2026-10-27). Not sent because no SMTP is configured on the agent's machine | **User:** run the dry run, self test and send from `SEND-NOW.txt` with your own SMTP account, or drop it explicitly. Re-check that it applies to usb-next first, since it was last checked 2026-10-27 |
| K2 | vhci_hcd: runtime port count (`nports_per_hc` / `nr_hcs` module parameters) instead of the compile-time `CONFIG_USBIP_VHCI_HC_PORTS` / `NR_HCS` | tyeth-ai-assisted/usbip-utils branch `vhci-hcd-dkms` `49f50f1` (`vhci-hcd-dkms/`): an out-of-tree DKMS module, live on the bench Pi (64 ports; SuperSpeed hubs stay spec-capped at 15) | **No kernel-format patch exists.** Only the DKMS package | **User decision:** upstream it or keep it as DKMS. If upstream, an agent can cut a kernel-format patch against usb-next with a `checkpatch.pl` run (a `linux` checkout with `scripts/checkpatch.pl` is under the local usbip-utils-fork folder), then K1's send path applies |

## Espressif

| # | Item | Where it is | Status | Owner / next step |
|---|---|---|---|---|
| E1 | esp-usb: don't `abort()` on a BNA channel error | tyeth/esp-usb#2 (rebased onto espressif `master` `09eae69` on 2026-12-10) | Bug still upstream (`_buffer_parse_error()` default case). Fork PR green apart from the Espressif-internal checks | **User approval** to open on espressif/esp-usb as a small PR (WO-B8). Tracker: tyeth/esp-usb#1 |
| E2 | esp-usb: clear `waiting_halt` when a commanded halt completes | tyeth/esp-usb#3 (rebased 2026-12-10) | Bug still upstream (set at one site, never cleared) | Same as E1 (WO-B8) |
| E3 | esp-usb: optional dynamic host channel binding | tyeth/esp-usb#4 (rebased 2026-12-10, adapted to upstream's ISR-in-IRAM and PID reset); espressif/esp-usb#630 (draft, by tyeth-ai-assisted, older full version) | Needs hardware run HW-B7 before going upstream as a draft. #630 is superseded | **User:** HW-B7, then approve the upstream draft (WO-B8). Decide on closing #630 (D5) |
| E4 | esp-usb: hub/enumeration defects: `enum_proceed()` abort in `ENUM_STAGE_IDLE`, reset completion routed to a stale dev-tree node, `handle_recycle()` `wPortChange == 0` assert, no enumeration control-transfer timeout; and the hub-visibility API gap (`parent_dev_hdl` always NULL) | Fork fixes `5843672`, `95fe3f6`, `4e26f44`, `f03bba3`, `afe9c46` (ancestors of tyeth/esp-usb `2b7cf4c`, which the bridge pins) | Still present on espressif `master` `09eae69`. Nothing filed | **User approval** for one upstream issue per defect, with repros (WO-B9). Decide whether to offer the hub API as a PR |
| E5 | esp-usb: rebase the bridge's fork branch onto upstream, dropping the FS-only patch (now `usb_host_config_t.fsls_only`) and the toggle-reset API (now upstream) | tyeth/esp-usb `codex/hcd-dynamic-channels` `2b7cf4c` (pinned; not to be rewritten) | Fork-only work (WO-B10). The PR branches for E1-E3 are rebased; a new bridge branch is not cut yet | Agent (fork-only), then HW-B7 before any bridge pins it |
| E6 | esptool: `--trace` MarkupError | tyeth/esptool#4 (`1a473eb`, +49/-2 with a host test); issue tyeth/esptool#1 | Bug still upstream (`loader.py` escapes per line). Applies cleanly to espressif master | **User approval** for the upstream PR (WO-B11) |
| E7 | esptool: `read_flash` leaves `_port.timeout = 3` set | tyeth/esptool issue #3 (timeout half; the retry half was declined in espressif/esptool#1194) | Not written yet. Small: mirror `read_flash_nand`'s save/try/finally, plus a host test | **User approval** for the upstream PR (WO-B12) |
| E8 | esptool: hard reset over USB-Serial/JTAG | espressif/esptool#1201 (by tyeth, open since 2026-10-29, no review) | Tested on one chip only (Metro ESP32-P4) | **User:** HW-B9 (C6 + S3, direct and over USB/IP), then approve posting the results |

## Adafruit

| # | Item | Where it is | Status | Owner / next step |
|---|---|---|---|---|
| A1 | CircuitPython: keep BBPLL alive for USB-Serial/JTAG when it is not the console (ESP32-C5 EP0 stops after boot) | adafruit/circuitpython#11674 (by tyeth, **draft**, last updated 2026-11-03); issue adafruit/circuitpython#11673 | Open. The bridge was cleared: old tyeth-ai-assisted/esp-usbip-bridge#37 was closed | **User:** mark ready or update. Then re-test `esp/info` over the C5's own USB-Serial/JTAG through the bridge |
| A2 | Adafruit_TinyUSB_Arduino: host sleep / deinit | adafruit/Adafruit_TinyUSB_Arduino#634 | CHANGES_REQUESTED, 4 review threads still valid (F-B3 in the 2026-12-09 review); last updated 2026-12-08 | **User approval** for pushes and replies (F-B3) |
| A3 | esp-perfetto-logic: the changes the bridge's logic analyser needs | adafruit/esp-perfetto-logic#4 (by tyeth, draft) | Draft. Until it merges, tyeth/esp-usbip-bridge#7 carries local copies of `logic_capture` / `sump_io` | **User:** move it along (needs approval), then #7 switches to the upstream pin |
| A4 | Offer the S31 stack to adafruit/esp-usbip-bridge | tyeth/esp-usbip-bridge `main` (~85k lines ahead of adafruit `main`) | Prerequisites open (WO-B3): esp-idf on a release tag that supports the S31 (or the blocker written down), the esp-usb dependency on an adafruit or espressif ref, and the F-B4 cleanups | **User:** agree the plan (one PR or several), then approve |

## Reference only (no action)

- hathach/tinyusb#4265 (merged): DWC2 per-TT periodic split scheduler. See `docs/research-tinyusb-dwc2-split-scheduler.md`. It is relevant only if a bridge drops FS-only.

## Housekeeping

- When an item is sent, merged or dropped, update its row here with the link and date.
- Old tyeth-ai-assisted/esp-usbip-bridge#38 can be closed with a link to this file once it is on `main` (that is a write from the ai account, so the user's call).
