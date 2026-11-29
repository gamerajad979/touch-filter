#!/system/bin/sh
while [ ! -e /dev/uinput ] || [ ! -e /dev/input/event1 ]; do
    sleep 1
done
sleep 2
pkill -9 touch_filter 2>/dev/null
nohup /data/adb/touch_filter >/dev/null 2>&1 &
