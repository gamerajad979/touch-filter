#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <string.h>

#define DEV_PATH "/dev/input/event1"
#define MIN_X 50
#define MAX_X 11000
#define MIN_Y 10600
#define MAX_Y 13400
#define MAX_SLOTS 10

typedef struct {
    int raw_active;
    int out_active;
    int tracking_id;
    int x;
    int y;
    int touch_major;
    int width_major;
    int pressure;
    int has_major;
    int has_width;
    int has_pressure;
} SlotState;

void emit(int ufd, struct timeval tv, __u16 type, __u16 code, __s32 value) {
    struct input_event ev;
    ev.time = tv;
    ev.type = type;
    ev.code = code;
    ev.value = value;
    write(ufd, &ev, sizeof(ev));
}

int main() {
    int fd = open(DEV_PATH, O_RDONLY);
    if (fd < 0) return 1;
    if (ioctl(fd, EVIOCGRAB, 1) < 0) return 1;

    int ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (ufd < 0) return 1;

    struct uinput_user_dev uidev;
    memset(&uidev, 0, sizeof(uidev));
    snprintf(uidev.name, UINPUT_MAX_NAME_SIZE, "touchpanel-filtered");
    uidev.id.bustype = BUS_VIRTUAL;

    ioctl(ufd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    ioctl(ufd, UI_SET_EVBIT, EV_KEY);
    ioctl(ufd, UI_SET_EVBIT, EV_ABS);
    ioctl(ufd, UI_SET_EVBIT, EV_SYN);
    ioctl(ufd, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(ufd, UI_SET_KEYBIT, KEY_F4);
    ioctl(ufd, UI_SET_KEYBIT, KEY_POWER);

    int abs_codes[] = {
        ABS_MT_SLOT, ABS_MT_TOUCH_MAJOR, ABS_MT_WIDTH_MAJOR,
        ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID, ABS_MT_PRESSURE
    };

    struct input_absinfo abs;
    for (int i = 0; i < 7; i++) {
        ioctl(ufd, UI_SET_ABSBIT, abs_codes[i]);
        if (ioctl(fd, EVIOCGABS(abs_codes[i]), &abs) == 0) {
            uidev.absmin[abs_codes[i]] = abs.minimum;
            uidev.absmax[abs_codes[i]] = abs.maximum;
            uidev.absfuzz[abs_codes[i]] = abs.fuzz;
            uidev.absflat[abs_codes[i]] = abs.flat;
        }
    }

    write(ufd, &uidev, sizeof(uidev));
    if (ioctl(ufd, UI_DEV_CREATE) < 0) return 1;

    SlotState slots[MAX_SLOTS];
    memset(slots, 0, sizeof(slots));
    int cur_slot = 0;
    int last_out_slot = -1;
    int prev_btn_touch = 0;
    struct input_event ev;

    while (read(fd, &ev, sizeof(ev)) > 0) {
        if (ev.type == EV_ABS) {
            switch (ev.code) {
                case ABS_MT_SLOT:
                    if (ev.value >= 0 && ev.value < MAX_SLOTS) cur_slot = ev.value;
                    break;
                case ABS_MT_TRACKING_ID:
                    if (ev.value == -1) {
                        slots[cur_slot].raw_active = 0;
                    } else {
                        slots[cur_slot].raw_active = 1;
                        slots[cur_slot].tracking_id = ev.value;
                    }
                    break;
                case ABS_MT_POSITION_X:
                    slots[cur_slot].x = ev.value;
                    break;
                case ABS_MT_POSITION_Y:
                    slots[cur_slot].y = ev.value;
                    break;
                case ABS_MT_TOUCH_MAJOR:
                    slots[cur_slot].touch_major = ev.value;
                    slots[cur_slot].has_major = 1;
                    break;
                case ABS_MT_WIDTH_MAJOR:
                    slots[cur_slot].width_major = ev.value;
                    slots[cur_slot].has_width = 1;
                    break;
                case ABS_MT_PRESSURE:
                    slots[cur_slot].pressure = ev.value;
                    slots[cur_slot].has_pressure = 1;
                    break;
            }
        } else if (ev.type == EV_KEY && ev.code != BTN_TOUCH) {
            emit(ufd, ev.time, ev.type, ev.code, ev.value);
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            int any_valid_touch = 0;
            int changed = 0;

            for (int s = 0; s < MAX_SLOTS; s++) {
                int in_blocked = (slots[s].raw_active &&
                                  slots[s].x >= MIN_X && slots[s].x <= MAX_X &&
                                  slots[s].y >= MIN_Y && slots[s].y <= MAX_Y);
                int should_be_active = (slots[s].raw_active && !in_blocked);

                if (should_be_active) {
                    any_valid_touch = 1;
                    if (last_out_slot != s) {
                        emit(ufd, ev.time, EV_ABS, ABS_MT_SLOT, s);
                        last_out_slot = s;
                    }
                    if (!slots[s].out_active) {
                        emit(ufd, ev.time, EV_ABS, ABS_MT_TRACKING_ID, slots[s].tracking_id);
                        slots[s].out_active = 1;
                    }
                    emit(ufd, ev.time, EV_ABS, ABS_MT_POSITION_X, slots[s].x);
                    emit(ufd, ev.time, EV_ABS, ABS_MT_POSITION_Y, slots[s].y);
                    if (slots[s].has_major) emit(ufd, ev.time, EV_ABS, ABS_MT_TOUCH_MAJOR, slots[s].touch_major);
                    if (slots[s].has_width) emit(ufd, ev.time, EV_ABS, ABS_MT_WIDTH_MAJOR, slots[s].width_major);
                    if (slots[s].has_pressure) emit(ufd, ev.time, EV_ABS, ABS_MT_PRESSURE, slots[s].pressure);
                    changed = 1;
                } else if (slots[s].out_active) {
                    if (last_out_slot != s) {
                        emit(ufd, ev.time, EV_ABS, ABS_MT_SLOT, s);
                        last_out_slot = s;
                    }
                    emit(ufd, ev.time, EV_ABS, ABS_MT_TRACKING_ID, -1);
                    slots[s].out_active = 0;
                    changed = 1;
                }
            }

            if (any_valid_touch != prev_btn_touch) {
                emit(ufd, ev.time, EV_KEY, BTN_TOUCH, any_valid_touch);
                prev_btn_touch = any_valid_touch;
                changed = 1;
            }

            if (changed) {
                emit(ufd, ev.time, EV_SYN, SYN_REPORT, 0);
            }
        }
    }
    return 0;
}
