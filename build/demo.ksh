echo "ParkGate RT - QNX 8.0 target"
echo "QNX SDP 8.0 (QNX Everywhere) / QEMU x86_64 guest"
echo ""
echo "\$ uname -a"
uname -a
echo ""
echo "\$ /data/parklock --duration=120 --quiet &"
/data/parklock --duration=120 --quiet > /dev/null 2>&1 &
LPID=$!
sleep 3
echo ""
echo "\$ ls -l /dev/parkctl"
ls -l /dev/parkctl
echo ""
echo "\$ /data/parkctl info"
/data/parkctl info
echo ""
echo "\$ pidin -p $LPID    # control 62, supervisor 65, resmgr 10"
pidin -p $LPID
echo ""
echo "\$ /data/parkctl status"
/data/parkctl status
echo ""
echo "\$ /data/parkctl sim --scenario=arrival"
/data/parkctl sim --scenario=arrival
echo ""
echo "\$ /data/parkctl sim --scenario=obstruction   # beam blocked while closing"
/data/parkctl sim --scenario=obstruction
echo ""
echo "\$ /data/parkctl status   # obstruction reaction timed on the target"
/data/parkctl status
echo ""
echo "\$ /data/parkctl event stall:250   # control thread stops for 250 ms"
/data/parkctl event stall:250
sleep 1
echo ""
echo "\$ /data/parkctl status   # watchdog fired: gate forced OPEN, alarm latched"
/data/parkctl status
echo ""
echo "\$ /data/parkctl fault none   # operator reset"
/data/parkctl fault none
echo ""
echo "\$ /data/parkctl bench --cycles=6"
/data/parkctl bench --cycles=6
echo ""
echo "\$ kill $LPID"
kill $LPID
sleep 2
