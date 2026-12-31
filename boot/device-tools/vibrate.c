/* SPDX-License-Identifier: MIT */
/* vibrate DEV [MS]: play a rumble effect on a force-feedback input device for MS ms. */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    struct ff_effect e;
    struct input_event play;
    int fd, ms = argc > 2 ? atoi(argv[2]) : 500;

    if (argc < 2) {
        fprintf(stderr, "usage: vibrate /dev/input/eventN [ms]\n");
        return 2;
    }
    fd = open(argv[1], O_RDWR);
    if (fd < 0) {
        perror(argv[1]);
        return 1;
    }
    memset(&e, 0, sizeof(e));
    e.type = FF_RUMBLE;
    e.id = -1;
    e.u.rumble.strong_magnitude = 0xc000;
    e.replay.length = ms;
    if (ioctl(fd, EVIOCSFF, &e) < 0) {
        perror("EVIOCSFF");
        return 1;
    }
    memset(&play, 0, sizeof(play));
    play.type = EV_FF;
    play.code = e.id;
    play.value = 1;
    if (write(fd, &play, sizeof(play)) != sizeof(play)) {
        perror("play");
        return 1;
    }
    usleep((ms + 100) * 1000);
    return 0;
}
