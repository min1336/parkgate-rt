echo "ParkGate RT probe"
echo "--- pidin info ---"
pidin info
echo "--- pidin syspage=asinfo ---"
pidin syspage=asinfo
echo "--- start parklock ---"
/proc/boot/parklock --duration=60 --quiet &
LPID=$!
sleep 2
echo "--- parkctl info ---"
/proc/boot/parkctl info
echo "--- pidin -p ---"
pidin -p $LPID
echo "--- parkctl status ---"
/proc/boot/parkctl status
kill $LPID
