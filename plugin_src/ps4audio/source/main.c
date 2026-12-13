// ps4audio : recoit de l'audio PCM en UDP (depuis l'appli Android PS4 Audio)
// et le joue sur la PS4 via sceAudioOut (port BGM).
// Format attendu : PCM 16 bits, stereo, 48000 Hz, little-endian, port UDP 9090.

#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "plugin_common.h"
#include <orbis/libkernel.h>
#include <orbis/AudioOut.h>
#include <orbis/UserService.h>
#include <orbis/Net.h>

attr_public const char *g_pluginName = "ps4audio";
attr_public const char *g_pluginDesc = "Audio UDP depuis le telephone";
attr_public const char *g_pluginAuth = "perso";
attr_public uint32_t g_pluginVersion = 0x00000100; // 1.00

#define PORT        9090
#define GRAIN       256                 // frames par envoi (multiple de 256)
#define GRAIN_BYTES (GRAIN * 4)         // stereo 16 bits = 4 octets par frame
#define RING_SIZE   65536               // puissance de 2
#define PORT_TYPE_BGM 1                 // valeur du port BGM

// Structure d'adresse definie ici (absente de cette toolchain)
typedef struct {
    uint8_t  sin_len;
    uint8_t  sin_family;
    uint16_t sin_port;
    struct { uint32_t s_addr; } sin_addr;
    uint16_t sin_vport;
    char     sin_zero[6];
} MySockaddrIn;

static volatile bool g_run = false;
static volatile uint32_t g_head = 0;    // ecrit par le thread reseau
static volatile uint32_t g_tail = 0;    // lu par le thread audio
static uint8_t g_ring[RING_SIZE];

static void *net_thread(void *arg)
{
    sceNetInit();   // erreur ignoree si deja initialise par le jeu

    int s = sceNetSocket("ps4audio", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_DGRAM, 0);
    if (s < 0) {
        final_printf("ps4audio: socket erreur 0x%08x\n", s);
        scePthreadExit(NULL);
        return NULL;
    }

    MySockaddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = ORBIS_NET_AF_INET;
    addr.sin_port = sceNetHtons(PORT);
    addr.sin_addr.s_addr = 0;           // INADDR_ANY

    int r = sceNetBind(s, (OrbisNetSockaddr *)&addr, sizeof(addr));
    if (r < 0) {
        final_printf("ps4audio: bind erreur 0x%08x\n", r);
        sceNetSocketClose(s);
        scePthreadExit(NULL);
        return NULL;
    }
    final_printf("ps4audio: ecoute sur le port %d\n", PORT);

    static uint8_t pkt[2048];
    while (g_run) {
        int n = sceNetRecvfrom(s, pkt, sizeof(pkt), 0, NULL, NULL);
        if (n <= 0) {
            sceKernelUsleep(1000);
            continue;
        }
        for (int i = 0; i < n; i++) {
            uint32_t next = (g_head + 1) & (RING_SIZE - 1);
            if (next == g_tail) break;  // tampon plein : on jette
            g_ring[g_head] = pkt[i];
            g_head = next;
        }
    }
    sceNetSocketClose(s);
    scePthreadExit(NULL);
    return NULL;
}

static void *audio_thread(void *arg)
{
    sceAudioOutInit();
    int h = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM,
                            PORT_TYPE_BGM, 0, GRAIN, 48000,
                            ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (h < 0) {
        final_printf("ps4audio: AudioOutOpen erreur 0x%08x\n", h);
        scePthreadExit(NULL);
        return NULL;
    }
    final_printf("ps4audio: sortie audio ouverte (handle %d)\n", h);

    static uint8_t out[GRAIN_BYTES];
    while (g_run) {
        uint32_t avail = (g_head - g_tail) & (RING_SIZE - 1);
        if (avail >= GRAIN_BYTES) {
            for (int i = 0; i < GRAIN_BYTES; i++) {
                out[i] = g_ring[g_tail];
                g_tail = (g_tail + 1) & (RING_SIZE - 1);
            }
        } else {
            memset(out, 0, GRAIN_BYTES);    // silence si pas assez de donnees
        }
        sceAudioOutOutput(h, out);          // bloque ~5,3 ms
    }
    sceAudioOutClose(h);
    scePthreadExit(NULL);
    return NULL;
}

int32_t attr_public plugin_load(int32_t argc, const char *argv[])
{
    final_printf("[GoldHEN] %s Plugin Started.\n", g_pluginName);
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);
    boot_ver();

    g_run = true;
    OrbisPthread t1, t2;
    scePthreadCreate(&t1, NULL, net_thread, NULL, "ps4audio_net");
    scePthreadCreate(&t2, NULL, audio_thread, NULL, "ps4audio_aud");
    NotifyStatic(TEX_ICON_SYSTEM, "ps4audio charge (UDP 9090)");
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char *argv[])
{
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);
    g_run = false;
    final_printf("[GoldHEN] %s Plugin Ended.\n", g_pluginName);
    return 0;
}

s32 attr_module_hidden module_start(s64 argc, const void *args)
{
    return 0;
}

s32 attr_module_hidden module_stop(s64 argc, const void *args)
{
    return 0;
}
