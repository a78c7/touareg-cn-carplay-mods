"""Host replay of production scanner, blits and EGL submit with injected QNX errors.
Optional arguments: probe P6 files (first normal 160x64 tile, then a white transient).
No QNX runtime, network, actual log paths or private fixtures required.
"""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

RENDER = Path(__file__).resolve().parents[2] / 'src/cl_render'
SOURCE = (RENDER / 'v23_gles.c').read_text()


def section(start, end):
    i = SOURCE.index(start)
    return SOURCE[i:SOURCE.index(end, i)]


# Import the routines verbatim. Mock only the driver, monotonic sample clock
# and filesystem side effects. The production event worker writes in cwd.
STUBS = r"""
#include <assert.h>
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include "v23_probe_recovery.h"
#include "v23_white_streak.h"
#include "cl_flash_ring.h"
#undef CL_FLASH_RING_PATH
#define CL_FLASH_RING_PATH "flash_ring.log"
#undef CL_FLASH_MARK_REQ_PATH
#define CL_FLASH_MARK_REQ_PATH "flash_mark_req"
#define open(path,flags) open("events",flags)
#include "cl_display_events.h"
#undef open
#define access(a,b) (-1)
#define stat(a,b) (-1)
#define v23_diag(...) ((void)0)
#define v23_probe_write_ppm(...) ((void)0)
#define v23_detect_night_rgbx(...) (abort(),0)
#define MAX_SURFACES 1
#define EGL_TRUE 1
typedef void *screen_pixmap_t, *screen_buffer_t, *EGLDisplay, *EGLSurface;
static int swap_ok;
#define eglSwapBuffers(d,s) (swap_ok)
#define eglGetError() 0x300d
enum { SCREEN_BLIT_SOURCE_X, SCREEN_BLIT_SOURCE_Y, SCREEN_BLIT_SOURCE_WIDTH,
    SCREEN_BLIT_SOURCE_HEIGHT, SCREEN_BLIT_DESTINATION_X, SCREEN_BLIT_DESTINATION_Y,
    SCREEN_BLIT_DESTINATION_WIDTH, SCREEN_BLIT_DESTINATION_HEIGHT, SCREEN_BLIT_END };
static struct {void *scr_ctx, *decode_bufs[1]; int frames_displayed;} g_dec;
static uint64_t us = 50000000;
static uint64_t v23_now_us(void) {return us;}
static int cl_shm_live_backlog(void) {return 0;}
static int failure;
static int cl_flush_blits_idle(void) {return failure == 3 ? -1 : 0;}
static int screen_blit(void *,void *,void *,const int *);
"""

HARNESS = r"""
enum { W=1920, H=639, PAD=23 };
static uint8_t image[V23_PROBE_BYTES], probe[V23_PROBE_BYTES];
static uint8_t pixels[(4*W+PAD)*H], pool[3][W*H*4];
static int screen_blit(void *ctx,void *dst,void *input,const int *attr) {
    if (dst == probe) {
        if (failure == 1) {errno=EIO; return -1;}
        memcpy(probe,image,sizeof probe);
    } else {
        assert(dst==pixels);
        if (failure == 2) {errno=EINVAL; return -1;}
        for(int y=0;y<H;y++) for(int x=0;x<W;x++) {
            const uint8_t *p=image+4*((y*64/H)*160+x*160/W);
            uint8_t *row=pixels+y*g_v23_map.stride;
            if (g_v23_map.is_rgb565) {
                unsigned v=(p[2]>>3)<<11 | (p[1]>>2)<<5 | (p[0]>>3);
                row[2*x]=(uint8_t)v; row[2*x+1]=(uint8_t)(v>>8);
            } else memcpy(row+4*x,p,4);
        }
    }
    return 0;
}
int main(int argc,char **argv) {
    if (argc==1) {
        assert(cl_events_start());
        for (unsigned i=1;i<=1000;i++) cl_note_event(CL_SWAP_FAIL,i,31,1,0,0x300d);
        for (int i=0;i<1000;i++) {
            struct stat st;
            if (fstat(STDOUT_FILENO,&st)==0 && st.st_size>0) return 0;
            usleep(1000);
        }
        return 1;
    }
    int fmt=atoi(argv[1]), stride=W*(fmt?2:4)+PAD;
    int a[17]={0}; a[13]=W; a[15]=H;
    g_v23_map.initialized=1; g_v23_map.width=W; g_v23_map.height=H;
    g_v23_map.stride=stride; g_v23_map.is_rgb565=fmt;
    g_v23_map.ptr=g_v23_map.buf=pixels;
    for(int i=0;i<3;i++) g_v23_map.cpu_buf[i]=pool[i];
    g_v23_probe.ready=1; g_v23_probe.stride=160*4;
    g_v23_probe.ptr=g_v23_probe.buf=probe;
    /* No worker here: inspect queue deterministically, including error bursts. */
    cl_events_enabled=1;
    int code;
    while ((code=getchar())!=EOF) {
        assert(fread(image,1,sizeof image,stdin)==sizeof image);
        g_v23_map.sample_bytes=code==4 ? 0 : (size_t)stride*H;
        failure=code==4 ? 1 : code;
        us+=33333; ++g_dec.frames_displayed;
        int sent=v23_map_on_decoded_frame(0,a);
        printf("%d %u %u %u\n",sent,g_v23_map.seq,g_v23_probe.shield_blocked,g_v23_probe.count);
        g_v23_map.has_fresh=0;
    }
    assert(!v23_present(NULL,NULL,1,19,2,CL_SWAP_FAIL));
    swap_ok=1;
    assert(v23_present(NULL,NULL,2,20,0,CL_SWAP_FAIL));
    assert(cl_limits[CL_SWAP_FAIL].count==1);
    for (unsigned i=0;i<cl_put;i++) {
        char line[224];
        int n=cl_format_event(line,sizeof line,&cl_events[i]);
        assert(n>0 && n<(int)sizeof line);
        fputs(line,stderr);
    }
    return 0;
}
"""


def replay(exe, fmt, seq):
    raw = b''.join(bytes([code])+frame for code,frame in seq)
    r = subprocess.run([exe, str(fmt)], input=raw, capture_output=True)
    if r.returncode:
        raise RuntimeError(r.stderr.decode())
    log = r.stderr.decode()
    assert 'DISPLAY_EVT egl wall_ms=' in log and 'frame=1 seq=19 slot=2 rc=0 err=12301' in log
    return [tuple(map(int,row.split())) for row in r.stdout.splitlines()], log


def fixtures(paths):
    normal = b''.join(bytes([55 if i%4<2 else 125]*3+[255]) for i in range(160*64))
    yield normal, b'\xff'*len(normal)
    seen = set()
    for path in paths:
        data = Path(path).read_bytes()
        digest = hashlib.sha256(data).digest()
        if digest in seen:
            continue
        seen.add(digest)
        magic, dims, depth, rgb = data.split(b'\n',3)
        width, height = dims.split()
        assert (magic,width,depth)==(b'P6',b'160',b'255') and int(height)>=128
        assert len(rgb)==160*int(height)*3
        buf = bytearray(2*40960)
        for i in range(3):
            buf[i::4] = rgb[2-i:61440:3]
        yield buf[:40960],buf[40960:]


def main():
    assert SOURCE.count("if (!ready_written && posted)") == 2
    code = STUBS + section('#define V23_CPU_SLOTS', '/* g_v23_stop') + \
        section('typedef struct {\n    pthread_mutex_t mx;', 'static void *v23_render_thread_entry') + \
        section('static inline int v23_is_hot_chroma', 'static void v23_probe_init_classic') + \
        section('static int v23_present_ex(', 'static int v23_classic_should_shield') + \
        section('static int v23_map_on_decoded_frame(', '/* ---- GLSL') + HARNESS
    with tempfile.TemporaryDirectory() as tmp:
        exe = str(Path(tmp)/'replay')
        subprocess.run([os.getenv('CC','cc'),'-x','c','-std=gnu11','-O1','-g',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I',RENDER,'-pthread','-o',exe,'-'], input=code.encode(),check=True)
        events = Path(tmp)/'events'
        with events.open('wb') as f:
            subprocess.run([exe], cwd=tmp, stdout=f, check=True, timeout=5)
        lines = events.read_text().splitlines()
        assert 1 <= len(lines) <= 2 and all('DISPLAY_EVT egl wall_ms=' in line for line in lines)
        print('PASS bounded async event writer')
        for fmt in (0,1):
            for num,(normal,bright) in enumerate(fixtures(sys.argv[1:])):
                for err in (0,1):
                    result,log = replay(exe,fmt,[(0,normal)]+[(err,bright)]*6+[(err,normal)])
                    assert [r[0] for r in result]==[1]+[0]*6+[1] and result[-1]==(1,2,6,2)
                    assert log.count('sample_hold')==2*err and log.count('sample_pass')==err
                # Opposite stale-probe case: a previous white probe cannot block a clean frame.
                result,log = replay(exe,fmt,[(0,normal),(0,bright),(1,normal),(2,bright),
                                              (3,bright),(4,bright),(0,normal)])
                assert [r[0] for r in result]==[1,0,1,0,0,1,1]
                assert result[-1]==(1,4,1,3)
                assert all('DISPLAY_EVT '+k in log for k in ('blit','sync','no_sample','sample_pass'))
            print('PASS', 'RGB565' if fmt else 'RGBX', 'synthetic +',num,'unique historical cases')


if __name__=='__main__':
    main()
