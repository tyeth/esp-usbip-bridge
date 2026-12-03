#!/bin/bash
cd /root/la_test; rm -f bridge.log
(timeout 200 python3 logtail.py 192.168.1.134 198 bridge.log &)
sleep 1
for spec in "1000000 32768" "1000000 65536" "1000000 131072" "3200000 65536" "3200000 131072" "10000000 65536" "1000000 32768"; do
  echo "== $spec"; python3 sump_dump.py /dev/ttyACM0 $spec m.bin | grep -E "got|odd|zero"
done
sleep 1; echo "== log lines: $(wc -l < bridge.log)"; tr -d '\r' < bridge.log | grep -iE "connected|overflow|parlio|E \(|precision" | sed 's/^.*esp - - - //' | head
