#!/bin/bash
for p in 0 1 2 3; do usbip detach -p $p >/dev/null 2>&1; done
sleep 3
usbip attach -r ${1:-192.168.1.134} -b ${2:-2-1}
for i in $(seq 1 20); do [ -e /dev/ttyACM0 ] && break; sleep 1; done
sleep 2
ls /dev/ttyACM*
