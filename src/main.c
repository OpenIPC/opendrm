/*
 * main.c - opendrm CLI utility
 *
 * Usage:
 *   opendrm [options] <command>
 *
 * Commands:
 *   list              List available display modes on the DRM device.
 *   info              Show connector / CRTC / plane information.
 *
 * Options:
 *   -d <device>       DRM device node (default: /dev/dri/card0).
 *   -h                Print this help message.
 *
 * SPDX-License-Identifier: MIT
 */

#include "opendrm.h"

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#define DEFAULT_DEVICE "/dev/dri/card0"

static void usage(const char *prog)
{
    fprintf(stderr,
            "Usage: %s [options] <command>\n"
            "\n"
            "Commands:\n"
            "  list        List available display modes\n"
            "  info        Show DRM connector/CRTC/plane information\n"
            "\n"
            "Options:\n"
            "  -d <device> DRM device node (default: %s)\n"
            "  -h          Show this help\n",
            prog, DEFAULT_DEVICE);
}

/* -------------------------------------------------------------------------
 * 'info' command helpers
 * --------------------------------------------------------------------- */

static const char *connector_type_name(uint32_t type)
{
    switch (type) {
    case DRM_MODE_CONNECTOR_VGA:        return "VGA";
    case DRM_MODE_CONNECTOR_DVII:       return "DVI-I";
    case DRM_MODE_CONNECTOR_DVID:       return "DVI-D";
    case DRM_MODE_CONNECTOR_DVIA:       return "DVI-A";
    case DRM_MODE_CONNECTOR_Composite:  return "Composite";
    case DRM_MODE_CONNECTOR_SVIDEO:     return "SVIDEO";
    case DRM_MODE_CONNECTOR_LVDS:       return "LVDS";
    case DRM_MODE_CONNECTOR_Component:  return "Component";
    case DRM_MODE_CONNECTOR_9PinDIN:    return "DIN";
    case DRM_MODE_CONNECTOR_DisplayPort:return "DisplayPort";
    case DRM_MODE_CONNECTOR_HDMIA:      return "HDMI-A";
    case DRM_MODE_CONNECTOR_HDMIB:      return "HDMI-B";
    case DRM_MODE_CONNECTOR_TV:         return "TV";
    case DRM_MODE_CONNECTOR_eDP:        return "eDP";
    case DRM_MODE_CONNECTOR_VIRTUAL:    return "Virtual";
    case DRM_MODE_CONNECTOR_DSI:        return "DSI";
    case DRM_MODE_CONNECTOR_DPI:        return "DPI";
    default:                            return "Unknown";
    }
}

static const char *connection_name(drmModeConnection c)
{
    switch (c) {
    case DRM_MODE_CONNECTED:         return "connected";
    case DRM_MODE_DISCONNECTED:      return "disconnected";
    case DRM_MODE_UNKNOWNCONNECTION: return "unknown";
    default:                         return "?";
    }
}

static void print_plane_info(int fd, uint32_t crtc_index)
{
    drmModePlaneResPtr plane_res = drmModeGetPlaneResources(fd);
    if (!plane_res)
        return;

    for (uint32_t i = 0; i < plane_res->count_planes; i++) {
        drmModePlanePtr plane = drmModeGetPlane(fd, plane_res->planes[i]);
        if (!plane)
            continue;

        if (!(plane->possible_crtcs & (1u << crtc_index))) {
            drmModeFreePlane(plane);
            continue;
        }

        printf("    Plane %u: formats=[", plane->plane_id);
        for (uint32_t j = 0; j < plane->count_formats; j++) {
            uint32_t fmt = plane->formats[j];
            printf("%c%c%c%c",
                   (char)((fmt >>  0) & 0xff),
                   (char)((fmt >>  8) & 0xff),
                   (char)((fmt >> 16) & 0xff),
                   (char)((fmt >> 24) & 0xff));
            if (j + 1 < plane->count_formats)
                printf(",");
        }
        printf("]\n");
        drmModeFreePlane(plane);
    }
    drmModeFreePlaneResources(plane_res);
}

static void cmd_info(int fd)
{
    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        fprintf(stderr, "info: cannot get DRM resources: %m\n");
        return;
    }

    printf("CRTCs: %d\n", res->count_crtcs);
    for (int i = 0; i < res->count_crtcs; i++) {
        drmModeCrtc *crtc = drmModeGetCrtc(fd, res->crtcs[i]);
        if (!crtc)
            continue;
        printf("  CRTC %u: %ux%u\n",
               crtc->crtc_id, crtc->width, crtc->height);
        print_plane_info(fd, i);
        drmModeFreeCrtc(crtc);
    }

    printf("Connectors: %d\n", res->count_connectors);
    for (int i = 0; i < res->count_connectors; i++) {
        drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[i]);
        if (!conn)
            continue;
        printf("  Connector %u: %s-%u [%s] modes=%d\n",
               conn->connector_id,
               connector_type_name(conn->connector_type),
               conn->connector_type_id,
               connection_name(conn->connection),
               conn->count_modes);
        drmModeFreeConnector(conn);
    }

    drmModeFreeResources(res);
}

/* -------------------------------------------------------------------------
 * main
 * --------------------------------------------------------------------- */

int main(int argc, char *argv[])
{
    const char *device = DEFAULT_DEVICE;
    int opt;

    while ((opt = getopt(argc, argv, "d:h")) != -1) {
        switch (opt) {
        case 'd':
            device = optarg;
            break;
        case 'h':
            usage(argv[0]);
            return 0;
        default:
            usage(argv[0]);
            return 1;
        }
    }

    if (optind >= argc) {
        usage(argv[0]);
        return 1;
    }

    const char *cmd = argv[optind];

    /* Validate command before opening device for a clearer error message. */
    if (strcmp(cmd, "list") != 0 && strcmp(cmd, "info") != 0) {
        fprintf(stderr, "Unknown command: %s\n\n", cmd);
        usage(argv[0]);
        return 1;
    }

    int fd;
    int ret = drm_open(device, &fd);
    if (ret < 0) {
        fprintf(stderr, "Failed to open DRM device '%s'\n", device);
        return 1;
    }

    if (strcmp(cmd, "list") == 0) {
        drm_list_modes(fd);
    } else if (strcmp(cmd, "info") == 0) {
        cmd_info(fd);
    }

    drm_close(fd);
    return 0;
}
