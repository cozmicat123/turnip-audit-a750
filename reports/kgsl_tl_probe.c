#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define KGSL_IOC_TYPE 0x09
struct kgsl_timeline_create { uint64_t seqno; uint32_t id; uint32_t flags; };
struct kgsl_timeline_destroy { uint32_t id; uint32_t pad; };
#define IOCTL_KGSL_TIMELINE_CREATE _IOWR(KGSL_IOC_TYPE, 0x58, struct kgsl_timeline_create)
#define IOCTL_KGSL_TIMELINE_DESTROY _IOW(KGSL_IOC_TYPE, 0x5d, uint32_t)

int main(void) {
    int fd = open("/dev/kgsl-3d0", O_RDWR);
    if (fd < 0) { printf("open_err=%d (%s)\n", errno, strerror(errno)); return 0; }
    struct kgsl_timeline_create req = { .seqno = 0, .id = 0, .flags = 0 };
    int ret = ioctl(fd, IOCTL_KGSL_TIMELINE_CREATE, &req);
    printf("ioctl_ret=%d errno=%d (%s) id=%u\n", ret, ret < 0 ? errno : 0, ret < 0 ? strerror(errno) : "OK", req.id);
    if (ret == 0 && req.id) ioctl(fd, IOCTL_KGSL_TIMELINE_DESTROY, &req.id);
    close(fd);
    return 0;
}
