/*
 * MPC NES - direct ALSA PCM output for the ACVA3 codec.
 *
 * The ioctl setup and the ACVA3 device-choice heuristic are carried over from
 * the DOOM port.  DOOM mixed voices in its audio thread; here the emulator
 * produces interleaved stereo S16 frames, which are queued in a ring and
 * written to the S32_LE/S16_LE PCM by a small dedicated thread.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <sound/asound.h>

#include "mpc_audio.h"

#define OUTPUT_RATE_DEFAULT 44100
#define BLOCK_FRAMES 128
#define MAX_CHANNELS 32
#define RING_FRAMES 16384

struct pcm_cfg {
    int fd;
    unsigned rate;
    unsigned channels;
    unsigned format;
    unsigned period;
    unsigned buffer;
};

static struct pcm_cfg pcm;
static pthread_t audio_thread;
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ring_cond = PTHREAD_COND_INITIALIZER;
static atomic_int audio_running;
static atomic_int audio_restart;
static int thread_started;
static int sound_available;

static int16_t ring[RING_FRAMES * 2];
static unsigned ring_head;
static unsigned ring_count;
static unsigned ring_prefill_frames;
static unsigned long stat_queued_frames;
static unsigned long stat_underrun_blocks;
static unsigned long stat_dropped_frames;

static void hw_mask(struct snd_pcm_hw_params *p, int field, unsigned value)
{
    struct snd_mask *m = &p->masks[field - SNDRV_PCM_HW_PARAM_FIRST_MASK];
    memset(m, 0, sizeof *m);
    if (value < 256)
        m->bits[value >> 5] = 1u << (value & 31);
}

static void hw_interval(struct snd_pcm_hw_params *p, int field, unsigned value)
{
    struct snd_interval *iv = &p->intervals[field - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
    iv->min = value;
    iv->max = value;
    iv->integer = 1;
}

static void params_init(struct snd_pcm_hw_params *p, unsigned format,
                        unsigned channels, unsigned rate,
                        unsigned period, unsigned buffer)
{
    int n;
    memset(p, 0, sizeof *p);
    for (n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
        memset(p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK].bits, 0xff,
               sizeof p->masks[0].bits);
    for (n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++)
        p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].max = ~0u;
    p->rmask = p->info = ~0u;
    hw_mask(p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    hw_mask(p, SNDRV_PCM_HW_PARAM_FORMAT, format);
    hw_mask(p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    hw_interval(p, SNDRV_PCM_HW_PARAM_CHANNELS, channels);
    hw_interval(p, SNDRV_PCM_HW_PARAM_RATE, rate);
    hw_interval(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
    hw_interval(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, buffer);
}

static int configure_pcm_fd(int fd, struct pcm_cfg *out)
{
    static const unsigned formats[] = {SNDRV_PCM_FORMAT_S32_LE, SNDRV_PCM_FORMAT_S16_LE};
    static const unsigned rates[] = {44100, 48000};
    static const unsigned channels[] = {2, 6, 8, 4, 30, 32, 1};
    /* Try a larger device buffer first: the tiny 384-frame ACVA3 setting
       used by the DOOM port leaves only 8.7 ms of scheduling margin. */
    static const unsigned periods[] = {256, 512, 128};
    static const unsigned buffers[] = {4, 3, 2};
    unsigned fi, ri, ci, pi, bi;
    for (fi = 0; fi < sizeof formats / sizeof formats[0]; fi++)
        for (ri = 0; ri < sizeof rates / sizeof rates[0]; ri++)
            for (ci = 0; ci < sizeof channels / sizeof channels[0]; ci++)
                for (pi = 0; pi < sizeof periods / sizeof periods[0]; pi++)
                    for (bi = 0; bi < sizeof buffers / sizeof buffers[0]; bi++) {
                        struct snd_pcm_hw_params hp;
                        unsigned period = periods[pi];
                        unsigned buffer = period * buffers[bi];
                        params_init(&hp, formats[fi], channels[ci], rates[ri], period, buffer);
                        if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hp) == 0) {
                            if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) {
                                fprintf(stderr, "[mpc-nes/audio] PREPARE: %s\n", strerror(errno));
                                return -1;
                            }
                            memset(out, 0, sizeof *out);
                            out->fd = fd;
                            out->rate = rates[ri];
                            out->channels = channels[ci];
                            out->format = formats[fi];
                            out->period = period;
                            out->buffer = buffer;
                            return 0;
                        }
                    }
    return -1;
}

static int pcm_open_device(void)
{
    char preferred[64] = "";
    const char *forced = getenv("MPC_NES_PCM_DEV");
    FILE *cards = fopen("/proc/asound/cards", "r");
    if (forced && *forced)
        snprintf(preferred, sizeof preferred, "%s", forced);
    else if (cards) {
        char line[256];
        int pass;
        for (pass = 0; pass < 2 && !preferred[0]; pass++) {
            rewind(cards);
            while (fgets(line, sizeof line, cards)) {
                const char *p = line;
                if (pass == 0) {
                    if (!strstr(line, "ACVA")) continue;
                } else if (!strstr(line, "MPC") && !strstr(line, "AKAI")) {
                    continue;
                }
                while (*p == ' ' || *p == '\t') p++;
                if (*p >= '0' && *p <= '9')
                    snprintf(preferred, sizeof preferred, "/dev/snd/pcmC%dD0p", atoi(p));
                if (preferred[0]) break;
            }
        }
    }
    if (cards) fclose(cards);
    if (preferred[0] && access(preferred, F_OK) == 0) {
        int fd = open(preferred, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0 && configure_pcm_fd(fd, &pcm) == 0) {
            fprintf(stderr, "[mpc-nes/audio] using %s\n", preferred);
            return 0;
        }
        if (fd >= 0) close(fd);
    }
    for (int card = 0; card < 8; card++) {
        char path[64];
        int fd;
        snprintf(path, sizeof path, "/dev/snd/pcmC%dD0p", card);
        if (access(path, F_OK) != 0)
            continue;
        fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (configure_pcm_fd(fd, &pcm) == 0) {
            fprintf(stderr, "[mpc-nes/audio] using %s\n", path);
            return 0;
        }
        close(fd);
    }
    return -1;
}

static int pcm_write_all(const int32_t *buf, unsigned frames)
{
    unsigned done = 0;
    int stalls = 0;
    while (done < frames && atomic_load(&audio_running)) {
        struct snd_xferi x;
        int rc, err;
        x.buf = (void *)(buf + (size_t)done * pcm.channels);
        x.frames = frames - done;
        x.result = 0;
        rc = ioctl(pcm.fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x);
        err = rc < 0 ? errno : x.result < 0 ? (int)-x.result : 0;
        if (err == EINTR)
            continue;
        if (err == EPIPE || err == ESTRPIPE) {
            if (ioctl(pcm.fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
                return -1;
            continue;
        }
        if (err == EAGAIN || (!err && x.result == 0)) {
            struct pollfd pfd;
            int ready;
            pfd.fd = pcm.fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            ready = poll(&pfd, 1, 100);
            if (ready < 0 && errno != EINTR)
                return -1;
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                if (ioctl(pcm.fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
                    return -1;
            }
            if (++stalls > 200)
                return -1;
            continue;
        }
        if (err) {
            errno = err;
            return -1;
        }
        if (x.result == 0)
            return -1;
        if ((unsigned long)x.result > frames - done)
            return -1;
        done += (unsigned)x.result;
        stalls = 0;
    }
    return 0;
}

static void *audio_main(void *unused)
{
    int32_t block[MAX_CHANNELS * BLOCK_FRAMES];
    int32_t left[BLOCK_FRAMES], right[BLOCK_FRAMES];
    int ever_started = 0;
    (void)unused;
    while (atomic_load(&audio_running)) {
        unsigned want = BLOCK_FRAMES;
        unsigned got = 0;
        unsigned f;
        if (atomic_exchange(&audio_restart, 0))
            ever_started = 0;
        pthread_mutex_lock(&ring_lock);
        while (!ever_started && atomic_load(&audio_running) &&
               ring_count < ring_prefill_frames) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 20 * 1000 * 1000;
            if (ts.tv_nsec >= 1000000000) {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000;
            }
            pthread_cond_timedwait(&ring_cond, &ring_lock, &ts);
        }
        if (!atomic_load(&audio_running)) {
            pthread_mutex_unlock(&ring_lock);
            break;
        }
        if (ring_count) {
            ever_started = 1;
            got = ring_count < want ? ring_count : want;
            for (f = 0; f < got; f++) {
                unsigned at = (ring_head + f) % RING_FRAMES;
                left[f] = ring[at * 2];
                right[f] = ring[at * 2 + 1];
            }
            ring_head = (ring_head + got) % RING_FRAMES;
            ring_count -= got;
        }
        pthread_mutex_unlock(&ring_lock);
        if (ever_started && got < want)
            __atomic_fetch_add(&stat_underrun_blocks, 1, __ATOMIC_RELAXED);
        memset(block, 0, sizeof block);
        if (pcm.format == SNDRV_PCM_FORMAT_S32_LE) {
            for (f = 0; f < got; f++) {
                block[f * pcm.channels + 0] = left[f] << 16;
                if (pcm.channels > 1)
                    block[f * pcm.channels + 1] = right[f] << 16;
            }
        } else {
            int16_t *out16 = (int16_t *)block;
            for (f = 0; f < got; f++) {
                out16[f * pcm.channels + 0] = (int16_t)left[f];
                if (pcm.channels > 1)
                    out16[f * pcm.channels + 1] = (int16_t)right[f];
            }
        }
        if (pcm_write_all(block, want) < 0) {
            fprintf(stderr, "[mpc-nes/audio] PCM write failed: %s\n", strerror(errno));
            break;
        }
    }
    atomic_store(&audio_running, 0);
    return NULL;
}

int mpc_audio_init(void)
{
    memset(&pcm, 0, sizeof pcm);
    pcm.fd = -1;
    ring_head = ring_count = 0;
    atomic_store(&audio_restart, 0);
    stat_queued_frames = stat_underrun_blocks = stat_dropped_frames = 0;
    if (getenv("MPC_NES_NOSOUND")) {
        fprintf(stderr, "[mpc-nes/audio] sound disabled by MPC_NES_NOSOUND\n");
        return 0;
    }
    if (pcm_open_device() < 0) {
        fprintf(stderr, "[mpc-nes/audio] no usable ALSA PCM playback device; continuing without sound\n");
        return 0;
    }
    fprintf(stderr, "[mpc-nes/audio] PCM %u Hz, %u ch, %s, period %u, buffer %u\n",
            pcm.rate, pcm.channels,
            pcm.format == SNDRV_PCM_FORMAT_S32_LE ? "S32_LE" : "S16_LE",
            pcm.period, pcm.buffer);
    ring_prefill_frames = (pcm.rate * 4 + 59) / 60; /* about 67 ms */
    if (getenv("MPC_NES_AUDIO_PREFILL")) {
        unsigned long v = strtoul(getenv("MPC_NES_AUDIO_PREFILL"), NULL, 10);
        if (v > 0 && v < RING_FRAMES)
            ring_prefill_frames = (unsigned)v;
    }
    fprintf(stderr, "[mpc-nes/audio] ring prefill %u frames (~%u ms), capacity %u frames\n",
            ring_prefill_frames, ring_prefill_frames * 1000 / pcm.rate, RING_FRAMES);
    atomic_store(&audio_running, 1);
    if (pthread_create(&audio_thread, NULL, audio_main, NULL) != 0) {
        fprintf(stderr, "[mpc-nes/audio] could not create audio thread\n");
        atomic_store(&audio_running, 0);
        ioctl(pcm.fd, SNDRV_PCM_IOCTL_DROP);
        close(pcm.fd);
        pcm.fd = -1;
        return 0;
    }
    thread_started = 1;
    sound_available = 1;
    return 1;
}

int mpc_audio_rate(void)
{
    return sound_available ? (int)pcm.rate : 0;
}

void mpc_audio_write(const int16_t *stereo, int frames)
{
    int i;
    if (!sound_available || frames <= 0 || !stereo)
        return;
    if (frames > RING_FRAMES)
        frames = RING_FRAMES;
    pthread_mutex_lock(&ring_lock);
    if (ring_count + (unsigned)frames > RING_FRAMES) {
        unsigned drop = ring_count + (unsigned)frames - RING_FRAMES;
        ring_head = (ring_head + drop) % RING_FRAMES;
        ring_count -= drop;
        stat_dropped_frames += drop;
    }
    for (i = 0; i < frames; i++) {
        unsigned at = (ring_head + ring_count) % RING_FRAMES;
        ring[at * 2] = stereo[i * 2];
        ring[at * 2 + 1] = stereo[i * 2 + 1];
        ring_count++;
    }
    stat_queued_frames += (unsigned long)frames;
    pthread_cond_signal(&ring_cond);
    pthread_mutex_unlock(&ring_lock);
}

unsigned mpc_audio_buffered_frames(void)
{
    unsigned n;
    pthread_mutex_lock(&ring_lock);
    n = ring_count;
    pthread_mutex_unlock(&ring_lock);
    return n;
}

void mpc_audio_flush(void)
{
    pthread_mutex_lock(&ring_lock);
    ring_head = ring_count = 0;
    pthread_mutex_unlock(&ring_lock);
    atomic_store(&audio_restart, 1);
}

void mpc_audio_shutdown(void)
{
    atomic_store(&audio_running, 0);
    pthread_mutex_lock(&ring_lock);
    pthread_cond_broadcast(&ring_cond);
    pthread_mutex_unlock(&ring_lock);
    if (thread_started) {
        pthread_join(audio_thread, NULL);
        thread_started = 0;
    }
    if (pcm.fd >= 0) {
        ioctl(pcm.fd, SNDRV_PCM_IOCTL_DROP);
        close(pcm.fd);
        pcm.fd = -1;
    }
    fprintf(stderr, "[mpc-nes/audio] stats: queued=%lu frames, underrun_blocks=%lu, dropped=%lu, prefill=%u\n",
            stat_queued_frames, __atomic_load_n(&stat_underrun_blocks, __ATOMIC_RELAXED),
            stat_dropped_frames, ring_prefill_frames);
    sound_available = 0;
    ring_head = ring_count = 0;
}
