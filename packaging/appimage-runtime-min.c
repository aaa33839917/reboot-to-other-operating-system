/* 最小自解压 AppImage 运行时（免特权）：
 * 布局 [本 ELF][cpio newc payload]；扫描 "070701" 魔数定 payload 起点，
 * 逐条解析 newc 头解压到临时目录（目录 mkdir、文件写+chmod），
 * 设 APPDIR/APPIMAGE 后 exec $APPDIR/AppRun。无需 loop/mount/mknod。 */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#define CPIO_MAGIC "070701"
#ifndef PAYLOAD_OFF
#define PAYLOAD_OFF (-1)   /* 构建期 -DPAYLOAD_OFF=<runtime 字节数> 注入；缺省回退扫描 */
#endif

/* newc 头各字段为定长 8 位十六进制、无分隔符，必须截断解析 */
static unsigned hx(const char *p) {
    char b[9];
    memcpy(b, p, 8);
    b[8] = 0;
    return (unsigned)strtoul(b, NULL, 16);
}

int main(int argc, char **argv) {
    FILE *g = fopen("/proc/self/exe", "rb");
    if (!g) { perror("open self"); return 1; }
    long payload = PAYLOAD_OFF;
    if (payload < 0) {
        /* 回退：扫描 4096 对齐处的 cpio 魔数 */
        long off = 0;
        static unsigned char buf[4096];
        while (fread(buf, 1, 4096, g) == 4096) {
            for (long i = 0; i + 6 <= 4096; i += 4)
                if (!memcmp(buf + i, CPIO_MAGIC, 6)) { payload = off + i; break; }
            if (payload >= 0) break;
            off += 4096;
        }
    }
    if (payload < 0) { fprintf(stderr, "runtime: cpio magic not found\n"); return 1; }

    char tmp[] = "/tmp/.appimage-XXXXXX";
    if (!mkdtemp(tmp)) { perror("mkdtemp"); return 1; }

    long pos = payload;
    for (;;) {
        char hdr[110];
        if (fseek(g, pos, SEEK_SET) || fread(hdr, 1, 110, g) != 110) break;
        if (memcmp(hdr, CPIO_MAGIC, 6)) break;
        unsigned mode = hx(hdr + 14), size = hx(hdr + 54), ns = hx(hdr + 94);
        char name[4096];
        if (ns > sizeof name) break;
        if (fread(name, 1, ns - 1, g) != ns - 1) break;
        name[ns - 1] = 0;
        long hdr_end = (110 + ns + 3) & ~3L;
        long ent_end = pos + hdr_end + ((size + 3) & ~3L);  /* 绝对偏移 */
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s", tmp, name[0] == '.' ? name + 1 : name);
        if ((mode & 0170000) == 0040000) {
            mkdir(path, 0755);
        } else if (!strcmp(name, "TRAILER!!!")) {
            break;
        } else {
            char dir[PATH_MAX];
            snprintf(dir, sizeof dir, "%s", path);
            char *slash = strrchr(dir, '/');
            if (slash) { *slash = 0; mkdir(dir, 0755); }
            if (fseek(g, pos + hdr_end, SEEK_SET) || size) {
                FILE *o = fopen(path, "wb");
                if (!o) { perror(path); break; }
                static unsigned char data[65536];
                unsigned left = size;
                while (left) {
                    unsigned n = left > sizeof data ? sizeof data : left;
                    ssize_t r = fread(data, 1, n, g);
                    if (r <= 0) break;
                    fwrite(data, 1, r, o);
                    left -= r;
                    fseek(g, pos + hdr_end + (size - left), SEEK_SET);
                }
                fclose(o);
                chmod(path, mode & 0777);
            }
        }
        pos = ent_end;
        if (!strcmp(name, "TRAILER!!!")) break;
    }

    char appimage[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", appimage, sizeof appimage - 1);
    if (n > 0) { appimage[n] = 0; setenv("APPIMAGE", appimage, 1); }
    setenv("APPDIR", tmp, 1);
    char aprun[PATH_MAX];
    snprintf(aprun, sizeof aprun, "%s/AppRun", tmp);
    execv(aprun, argv);
    perror("execv AppRun");
    return 1;
}