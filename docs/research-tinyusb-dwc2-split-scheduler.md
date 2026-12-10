# Research note: TinyUSB DWC2 periodic split scheduler (hathach/tinyusb#4265)

Status: research only, nothing built. WO-B7 (old tyeth-ai-assisted/esp-usbip-bridge#39). Low priority.
Written 2026-12-10 against espressif/esp-usb `master` `09eae69`, the bridge's pinned fork
tyeth/esp-usb `2b7cf4c`, and hathach/tinyusb#4265, merged 2026-11-10.

## What #4265 does

The PR adds split-transaction support to TinyUSB's DWC2 host driver for full-speed (FS) and low-speed (LS) devices behind a high-speed (HS) hub. A split is how an HS host reaches an FS/LS device through the hub's transaction translator (TT).

**Periodic splits (interrupt and isochronous, USB 2.0 11.18).** These are scheduled per TT:
- the nearest HS hub, or one TT per port on a multi-TT hub;
- each endpoint gets a fixed budget slot on its TT when it is opened, and interrupt endpoints take the least-loaded of slots 0-3 by bus time;
- the start-split goes out in microframe Y-1;
- complete-splits start at SS+2, retry through the window, and are issued in the same order as their start-splits;
- isochronous OUT is cut into 188-byte BEGIN/MID/END pieces in consecutive microframes, and isochronous IN continues with MDATA.

**Rules forced by DWC2 core behaviour, measured on a bus analyser:**
- The periodic request queue never passes a request of the other frame parity.
- Periodic transactions only start ahead of non-periodic ones within a microframe, and never in its last eighth. So "late" complete-splits are enabled before those for the next microframe, or pushed one microframe on.
- A Genesys 05e3:0610 TT corrupts an isochronous OUT packet if any other start-split for that TT lands between BEGIN and END. Interrupt start-splits are held until the END.

**Non-periodic splits and slave-mode fixes:**
- One packet per split OUT transaction. A multi-packet split OUT used to go out back to back with the same toggle and hang.
- Complete-split OUT programmed with no data.
- TX FIFO accounting on disable.

**NAK pacing (`max_nak`, default 3 per transfer per frame):** software-retried NAKs are parked until the next SOF. Without this, an idle bulk IN behind a hub (a CDC device with nothing to send) took 155k-398k interrupts per second on an ESP32-P4 and starved the main loop. That happened in DMA mode too, because every split NAK is a software retry.

**Aborts:**
- every aborted channel is retired at its halt;
- the halt wait is bounded to about 2 ms of SOFs;
- an aborted DMA split whose start-split the TT accepted runs its complete-split to a result first.

**Size and bench:**
- About 4.3k lines, with a design doc (`docs/design/dwc2_split_scheduler.rst`) and 40 host unit tests.
- Bench: STM32U5A5 and ESP32-P4 hosts, a Genesys multi-TT hub, and a USB analyser on the HS segment.

## Does esp-usb's HCD need the same?

**Not today, because it has no split support at all.**
- esp-usb never programs HCSPLT.
- `hub.c` rejects any FS/LS device that enumerates behind an HS hub: `Connected device is FS, transaction translator (TT) is not supported`, and the port is disabled.
- `ext_hub.c` warns `Transaction Translator has not been implemented yet` for single- and multi-TT hubs (IDF-10059).
- The fork `2b7cf4c` is the same.

**The bridge avoids TTs entirely.**
- It builds with `USB_DWC_FSLS_ONLY` (top-level `CMakeLists.txt`), so the root port never chirps to HS.
- Every hub then runs at FS and forwards FS/LS traffic without a TT, which is why FS devices behind GL850G and Realtek hubs work on the S31 and P4 bridges.
- Upstream now offers the same thing as `usb_host_config_t.fsls_only` (WO-B10 drops the fork patch for it).

**Where #4265 becomes relevant.** It matters only if a bridge drops FS-only to get HS throughput on the P4/S31 HS port, for HS MSC or many devices behind one HS hub. Then esp-usb would need, in order:
1. **Split transactions at all** in `hcd_dwc.c`:
   - HCSPLT hub address and port, from the device tree's nearest HS hub and its TT model;
   - start-/complete-split sequencing for control and bulk;
   - one packet per split OUT.
   #4265's non-periodic and slave-mode fixes are the checklist; esp-usb is DMA-only, so the slave FIFO items do not apply.
2. **A periodic split scheduler.** #4265's per-TT slot budget, the complete-split ordering, and the late complete-split rule derived from DWC2 queue behaviour carry over almost directly. The ESP32-P4 is one of its two test hosts.
3. **NAK pacing for split bulk IN.**
   - This collides with the fork's dynamic channel binding: a parked CDC listener behind an HS hub would raise the same 100k+ irq/s storm, because split NAKs are software-retried.
   - The parked-listener rotation (`CONFIG_USB_HOST_PARKED_IN_*`) caps how many listeners hold channels. It does not pace NAK retries, so it would need `max_nak`-style SOF parking as well.
4. **Abort semantics for splits.** A TT holds an accepted start-split until its complete-split. The bridge's URB unlink and cancel paths (`usb_host_transfer_cancel_control()`, dynamic channel yield) would have to drain the complete-split first, as #4265's abort fold does.

The fork's dynamic-channel work does not cover any of this. Its scheduler binds channels for CTRL/BULK and optionally INTR IN pipes, and has no notion of microframes or TT budgets.

## What bench would show the problem

**Step 0 (no hardware needed):**
- Build a bridge without `USB_DWC_FSLS_ONLY` (or with `fsls_only = false` once WO-B10 lands) on a P4 or S31 HS port.
- Put any FS device behind an HS hub. Expected: the `TT is not supported` error and no enumeration. This confirms the gap.

**Once basic split support exists, one bench exercises everything #4265 fixed:**
- **Bridge:** a P4 or S31 on its HS port, built HS. Capture `/api/usb/enum_events` and the claims ledger.
- **Hub:** a multi-TT HS hub (Genesys 05e3:0610, as in #4265) plus a single-TT GL850G, to cover both TT models.
- **Devices behind the hub:**
  - an FS HID mouse streaming at 100-1000 reports/s (interrupt IN): look for lost reports and complete-split timing;
  - an LS keyboard or mouse (LS through TT);
  - a CDC-ACM device that sends nothing (idle bulk IN): look for the interrupt storm and the bridge's main loop and USB/IP latency;
  - a UAC2 speaker or mic: look for isochronous OUT and IN pieces;
  - an MSC stick for bulk throughput at the same time.
- **Measurement:**
  - A USB analyser on the HS segment (USBPV or Beagle 480) is the only way to see complete-split order and microframe placement.
  - Without one, use HID report counts per second on the Linux client and `/proc/interrupts`-style IRQ rates from a bridge debug counter.
- **Pass criteria (from #4265):**
  - 0 lost HID reports with no injected latency;
  - complete-splits at SS+2;
  - 0 complete-split order violations;
  - ISO OUT pieces in consecutive microframes;
  - idle CDC IRQ rate in the tens of thousands per second, not hundreds of thousands;
  - unplug/replug every 3 s for several minutes with no babble or port disable.

## Recommendation

- Keep FS-only on all bridges. Nothing on today's benches needs a TT.
- Revisit only if HS throughput becomes a requirement. Then raise it upstream as an esp-usb feature request (IDF-10059 is the internal ticket) and link #4265 and its design doc as the reference implementation, rather than porting it into the fork.
- Any upstream filing needs the user's approval.
