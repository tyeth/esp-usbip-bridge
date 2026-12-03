#!/bin/bash
cd /root/la_test; rm -f bridge.log
(timeout 150 python3 logtail.py 192.168.1.134 148 bridge.log &)
sleep 2
for spec in "20000000 65536" "40000000 65536" "80000000 65536" "80000000 112000"; do
  echo "== $spec"; python3 sump_dump.py /dev/ttyACM0 $spec m.bin | grep -E "got|run lengths|sentinel|D0-2"
done
sleep 2; echo "== log lines: $(wc -l < bridge.log)"
tr -d '\r' < bridge.log | grep -iE "connected|overflow|precision|parlio|E \(" | sed 's/^.*esp - - - //' | head
