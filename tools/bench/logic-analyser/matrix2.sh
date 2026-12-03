#!/bin/bash
cd /root/la_test
for spec in "1000000 32768" "1000000 65536" "10000000 65536" "1000000 32768" "3200000 112000" "1000000 112000" "1000000 16384"; do
  echo "== $spec"; python3 sump_dump.py /dev/ttyACM0 $spec m.bin | grep -E "got|odd|sentinel|D0-2"
done
