/*
 * opendrm.c - OpenDRM: Linux DRM/KMS abstraction for embedded display output.
 *
 * SPDX-License-Identifier: MIT
 */

#include "opendrm.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <drm_fourcc.h>

/* -------------------------------------------------------------------------
 * Device management
 * --------------------------------------------------------------------- */

int drm_open(const char *path, int *fd)
{
    uint64_t cap;
    int ret;

    *fd = open(path, O_RDWR | O_CLOEXEC);
    if (*fd < 0) {
        ret = -errno;
        fprintf(stderr, "drm_open: cannot open '%s': %m\n", path);
        return ret;
    }

    ret = drmSetClientCap(*fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
    if (ret) {
        fprintf(stderr, "drm_open: failed to set universal planes cap: %d\n", ret);
        goto err_close;
    }

    ret = drmSetClientCap(*fd, DRM_CLIENT_CAP_ATOMIC, 1);
    if (ret) {
        fprintf(stderr, "drm_open: failed to set atomic cap: %d\n", ret);
        goto err_close;
    }

    if (drmGetCap(*fd, DRM_CAP_DUMB_BUFFER, &cap) < 0 || !cap) {
        fprintf(stderr, "drm_open: device '%s' does not support dumb buffers\n", path);
        ret = -EOPNOTSUPP;
        goto err_close;
    }

    if (drmGetCap(*fd, DRM_CAP_CRTC_IN_VBLANK_EVENT, &cap) < 0 || !cap) {
        fprintf(stderr, "drm_open: device '%s' does not support atomic KMS\n", path);
        ret = -EOPNOTSUPP;
        goto err_close;
    }

    return 0;

err_close:
    close(*fd);
    *fd = -1;
    return ret;
}

void drm_close(int fd)
{
    if (fd >= 0)
        close(fd);
}

/* -------------------------------------------------------------------------
 * Mode listing
 * --------------------------------------------------------------------- */

void drm_list_modes(int fd)
{
    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        fprintf(stderr, "drm_list_modes: cannot retrieve DRM resources: %m\n");
        return;
    }

    int found = 0;
    for (int i = 0; i < res->count_connectors; i++) {
        drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[i]);
        if (!conn)
            continue;
        if (conn->connection != DRM_MODE_CONNECTED) {
            drmModeFreeConnector(conn);
            continue;
        }

        uint32_t prev_h = 0, prev_v = 0, prev_r = 0;
        for (int j = 0; j < conn->count_modes; j++) {
            drmModeModeInfo *m = &conn->modes[j];
            if (m->hdisplay == prev_h && m->vdisplay == prev_v &&
                m->vrefresh == prev_r) {
                continue;
            }
            printf("%ux%u@%u\n", m->hdisplay, m->vdisplay, m->vrefresh);
            prev_h = m->hdisplay;
            prev_v = m->vdisplay;
            prev_r = m->vrefresh;
            found = 1;
        }
        drmModeFreeConnector(conn);
    }

    if (!found)
        fprintf(stderr, "drm_list_modes: no connected displays found\n");

    drmModeFreeResources(res);
}

/* -------------------------------------------------------------------------
 * Property helpers
 * --------------------------------------------------------------------- */

int64_t drm_get_property_value(int fd, drmModeObjectPropertiesPtr props,
                               const char *name)
{
    for (uint32_t i = 0; i < props->count_props; i++) {
        drmModePropertyPtr prop = drmModeGetProperty(fd, props->props[i]);
        if (!prop)
            continue;
        if (strcmp(prop->name, name) == 0) {
            int64_t val = (int64_t)props->prop_values[i];
            drmModeFreeProperty(prop);
            return val;
        }
        drmModeFreeProperty(prop);
    }
    return -1;
}

void drm_get_object_properties(int fd, struct drm_object *obj, uint32_t type)
{
    obj->props = drmModeObjectGetProperties(fd, obj->id, type);
    if (!obj->props) {
        fprintf(stderr, "drm_get_object_properties: cannot get properties for "
                "object %u: %m\n", obj->id);
        return;
    }

    obj->props_info = calloc(obj->props->count_props,
                             sizeof(*obj->props_info));
    if (!obj->props_info) {
        fprintf(stderr, "drm_get_object_properties: out of memory\n");
        drmModeFreeObjectProperties(obj->props);
        obj->props = NULL;
        return;
    }

    for (uint32_t i = 0; i < obj->props->count_props; i++)
        obj->props_info[i] = drmModeGetProperty(fd, obj->props->props[i]);
}

int drm_set_object_property(drmModeAtomicReq *req, struct drm_object *obj,
                            const char *name, uint64_t value)
{
    uint32_t prop_id = 0;

    for (uint32_t i = 0; i < obj->props->count_props; i++) {
        if (strcmp(obj->props_info[i]->name, name) == 0) {
            prop_id = obj->props_info[i]->prop_id;
            break;
        }
    }

    if (prop_id == 0) {
        fprintf(stderr, "drm_set_object_property: property '%s' not found on "
                "object %u\n", name, obj->id);
        return -EINVAL;
    }

    return drmModeAtomicAddProperty(req, obj->id, prop_id, value);
}

void drm_object_fini(struct drm_object *obj)
{
    if (!obj->props)
        return;
    for (uint32_t i = 0; i < obj->props->count_props; i++)
        drmModeFreeProperty(obj->props_info[i]);
    free(obj->props_info);
    drmModeFreeObjectProperties(obj->props);
    obj->props = NULL;
    obj->props_info = NULL;
}

/* -------------------------------------------------------------------------
 * Framebuffer management
 * --------------------------------------------------------------------- */

int drm_create_buf(int fd, struct drm_buf *buf)
{
    struct drm_mode_create_dumb creq = {
        .width  = buf->width,
        .height = buf->height,
        .bpp    = 32,
    };

    int ret = drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq);
    if (ret < 0) {
        fprintf(stderr, "drm_create_buf: cannot create dumb buffer: %m\n");
        return -errno;
    }
    buf->stride = creq.pitch;
    buf->size   = creq.size;
    buf->handle = creq.handle;

    uint32_t handles[4] = { buf->handle, 0, 0, 0 };
    uint32_t pitches[4] = { buf->stride, 0, 0, 0 };
    uint32_t offsets[4] = { 0, 0, 0, 0 };

    ret = drmModeAddFB2(fd, buf->width, buf->height, DRM_FORMAT_ARGB8888,
                        handles, pitches, offsets, &buf->fb, 0);
    if (ret) {
        fprintf(stderr, "drm_create_buf: cannot create framebuffer: %m\n");
        ret = -errno;
        goto err_destroy_dumb;
    }

    struct drm_mode_map_dumb mreq = { .handle = buf->handle };
    ret = drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq);
    if (ret) {
        fprintf(stderr, "drm_create_buf: cannot map dumb buffer: %m\n");
        ret = -errno;
        goto err_rm_fb;
    }

    buf->map = mmap(NULL, buf->size, PROT_READ | PROT_WRITE,
                    MAP_SHARED, fd, mreq.offset);
    if (buf->map == MAP_FAILED) {
        fprintf(stderr, "drm_create_buf: mmap failed: %m\n");
        ret = -errno;
        goto err_rm_fb;
    }

    memset(buf->map, 0, buf->size);
    return 0;

err_rm_fb:
    drmModeRmFB(fd, buf->fb);
err_destroy_dumb:
    {
        struct drm_mode_destroy_dumb dreq = { .handle = buf->handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
    }
    return ret;
}

void drm_destroy_buf(int fd, struct drm_buf *buf)
{
    if (buf->map && buf->map != MAP_FAILED) {
        munmap(buf->map, buf->size);
        buf->map = NULL;
    }
    if (buf->fb) {
        drmModeRmFB(fd, buf->fb);
        buf->fb = 0;
    }
    if (buf->handle) {
        struct drm_mode_destroy_dumb dreq = { .handle = buf->handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        buf->handle = 0;
    }
}

/* -------------------------------------------------------------------------
 * CRTC / plane selection helpers
 * --------------------------------------------------------------------- */

static int find_crtc(int fd, drmModeRes *res, drmModeConnector *conn,
                     struct drm_output *out)
{
    drmModeEncoder *enc = NULL;

    if (conn->encoder_id)
        enc = drmModeGetEncoder(fd, conn->encoder_id);

    if (enc) {
        if (enc->crtc_id) {
            uint32_t crtc = enc->crtc_id;
            drmModeFreeEncoder(enc);
            out->crtc.id   = crtc;
            out->saved_crtc = drmModeGetCrtc(fd, crtc);
            for (int i = 0; i < res->count_crtcs; i++) {
                if (res->crtcs[i] == crtc) {
                    out->crtc_index = i;
                    return 0;
                }
            }
        }
        drmModeFreeEncoder(enc);
    }

    for (int i = 0; i < conn->count_encoders; i++) {
        enc = drmModeGetEncoder(fd, conn->encoders[i]);
        if (!enc)
            continue;

        for (int j = 0; j < res->count_crtcs; j++) {
            if (!(enc->possible_crtcs & (1u << j)))
                continue;

            uint32_t crtc = res->crtcs[j];
            out->saved_crtc = drmModeGetCrtc(fd, crtc);
            drmModeFreeEncoder(enc);
            out->crtc.id    = crtc;
            out->crtc_index = j;
            return 0;
        }
        drmModeFreeEncoder(enc);
    }

    fprintf(stderr, "find_crtc: no usable CRTC for connector %u\n",
            conn->connector_id);
    return -ENOENT;
}

static int find_plane(int fd, struct drm_output *out, uint32_t format)
{
    drmModePlaneResPtr plane_res = drmModeGetPlaneResources(fd);
    if (!plane_res) {
        fprintf(stderr, "find_plane: drmModeGetPlaneResources failed: %m\n");
        return -ENOENT;
    }

    int ret = -ENOENT;
    for (uint32_t i = 0; i < plane_res->count_planes && ret != 0; i++) {
        uint32_t plane_id = plane_res->planes[i];
        drmModePlanePtr plane = drmModeGetPlane(fd, plane_id);
        if (!plane)
            continue;

        if (plane->possible_crtcs & (1u << out->crtc_index)) {
            for (uint32_t j = 0; j < plane->count_formats; j++) {
                if (plane->formats[j] == format) {
                    out->plane.id = plane_id;
                    ret = 0;
                    break;
                }
            }
        }
        drmModeFreePlane(plane);
    }

    if (ret)
        fprintf(stderr, "find_plane: no plane with format 0x%08x for CRTC %u\n",
                format, out->crtc.id);

    drmModeFreePlaneResources(plane_res);
    return ret;
}

/* -------------------------------------------------------------------------
 * Output lifecycle
 * --------------------------------------------------------------------- */

static struct drm_output *output_create(int fd, drmModeRes *res,
                                        drmModeConnector *conn,
                                        uint16_t width, uint16_t height,
                                        uint32_t vrefresh, uint32_t format)
{
    if (conn->connection != DRM_MODE_CONNECTED)
        return NULL;
    if (conn->count_modes == 0) {
        fprintf(stderr, "output_create: no modes on connector %u\n",
                conn->connector_id);
        return NULL;
    }

    struct drm_output *out = calloc(1, sizeof(*out));
    if (!out)
        return NULL;

    out->connector.id = conn->connector_id;

    /* Select display mode */
    int mode_idx = -1;
    int preferred_idx = -1;

    for (int i = 0; i < conn->count_modes; i++) {
        drmModeModeInfo *m = &conn->modes[i];
        if (m->type & DRM_MODE_TYPE_PREFERRED)
            preferred_idx = i;

        if (width > 0 && height > 0 && vrefresh > 0) {
            if (m->hdisplay == width && m->vdisplay == height &&
                m->vrefresh == vrefresh) {
                /* Prefer progressive modes */
                if (mode_idx < 0 || !(m->flags & DRM_MODE_FLAG_INTERLACE))
                    mode_idx = i;
            }
        }
    }

    if (width == 0 || height == 0 || vrefresh == 0) {
        /* No specific mode requested: use preferred or first */
        mode_idx = (preferred_idx >= 0) ? preferred_idx : 0;
    } else if (mode_idx < 0) {
        if (preferred_idx >= 0) {
            fprintf(stderr, "output_create: requested mode %ux%u@%u not found, "
                    "using preferred mode %ux%u@%u\n",
                    width, height, vrefresh,
                    conn->modes[preferred_idx].hdisplay,
                    conn->modes[preferred_idx].vdisplay,
                    conn->modes[preferred_idx].vrefresh);
            mode_idx = preferred_idx;
        } else {
            fprintf(stderr, "output_create: requested mode %ux%u@%u not found\n",
                    width, height, vrefresh);
            goto err_free;
        }
    }

    memcpy(&out->mode, &conn->modes[mode_idx], sizeof(out->mode));
    printf("output_create: using mode %ux%u@%u\n",
           out->mode.hdisplay, out->mode.vdisplay, out->mode.vrefresh);

    if (drmModeCreatePropertyBlob(fd, &out->mode, sizeof(out->mode),
                                  &out->mode_blob_id) != 0) {
        fprintf(stderr, "output_create: cannot create mode blob\n");
        goto err_free;
    }

    if (find_crtc(fd, res, conn, out) < 0)
        goto err_blob;

    if (find_plane(fd, out, format) < 0)
        goto err_blob;

    /* Load DRM object properties */
    drm_get_object_properties(fd, &out->connector, DRM_MODE_OBJECT_CONNECTOR);
    if (!out->connector.props)
        goto err_blob;

    drm_get_object_properties(fd, &out->crtc, DRM_MODE_OBJECT_CRTC);
    if (!out->crtc.props)
        goto err_conn_props;

    drm_get_object_properties(fd, &out->plane, DRM_MODE_OBJECT_PLANE);
    if (!out->plane.props)
        goto err_crtc_props;

    /* Allocate framebuffers */
    for (int i = 0; i < DRM_BUF_COUNT; i++) {
        out->bufs[i].width  = out->mode.hdisplay;
        out->bufs[i].height = out->mode.vdisplay;
        if (drm_create_buf(fd, &out->bufs[i]) < 0)
            goto err_bufs;
    }

    out->req = drmModeAtomicAlloc();
    if (!out->req) {
        fprintf(stderr, "output_create: cannot allocate atomic request\n");
        goto err_bufs;
    }

    return out;

err_bufs:
    for (int i = 0; i < DRM_BUF_COUNT; i++) {
        if (out->bufs[i].map)
            drm_destroy_buf(fd, &out->bufs[i]);
    }
    drm_object_fini(&out->plane);
err_crtc_props:
    drm_object_fini(&out->crtc);
err_conn_props:
    drm_object_fini(&out->connector);
err_blob:
    drmModeDestroyPropertyBlob(fd, out->mode_blob_id);
err_free:
    free(out);
    return NULL;
}

struct drm_output *drm_prepare(int fd,
                               uint16_t width, uint16_t height,
                               uint32_t vrefresh, uint32_t format)
{
    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        fprintf(stderr, "drm_prepare: cannot get DRM resources: %m\n");
        return NULL;
    }

    struct drm_output *out = NULL;
    for (int i = 0; i < res->count_connectors && !out; i++) {
        drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[i]);
        if (!conn)
            continue;
        out = output_create(fd, res, conn, width, height, vrefresh, format);
        drmModeFreeConnector(conn);
    }

    drmModeFreeResources(res);

    if (!out)
        fprintf(stderr, "drm_prepare: no usable output found\n");

    return out;
}

/* -------------------------------------------------------------------------
 * Atomic commit
 * --------------------------------------------------------------------- */

int drm_commit(int fd, struct drm_output *output, struct drm_buf *buf)
{
    drmModeAtomicReq *req = output->req;
    drmModeAtomicSetCursor(req, 0);

    if (drm_set_object_property(req, &output->connector, "CRTC_ID",
                                output->crtc.id) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->crtc, "MODE_ID",
                                output->mode_blob_id) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->crtc, "ACTIVE", 1) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "FB_ID", buf->fb) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "CRTC_ID",
                                output->crtc.id) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "SRC_X", 0) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "SRC_Y", 0) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "SRC_W",
                                (uint64_t)buf->width << 16) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "SRC_H",
                                (uint64_t)buf->height << 16) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "CRTC_X", 0) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "CRTC_Y", 0) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "CRTC_W",
                                buf->width) < 0)
        return -EINVAL;
    if (drm_set_object_property(req, &output->plane, "CRTC_H",
                                buf->height) < 0)
        return -EINVAL;

    uint32_t flags = DRM_MODE_ATOMIC_ALLOW_MODESET;

    /* Test first */
    int ret = drmModeAtomicCommit(fd, req,
                                  flags | DRM_MODE_ATOMIC_TEST_ONLY, NULL);
    if (ret < 0) {
        fprintf(stderr, "drm_commit: test-only atomic commit failed: %m\n");
        return ret;
    }

    ret = drmModeAtomicCommit(fd, req, flags, NULL);
    if (ret < 0)
        fprintf(stderr, "drm_commit: atomic commit failed: %m\n");

    return ret;
}

/* -------------------------------------------------------------------------
 * Cleanup
 * --------------------------------------------------------------------- */

void drm_cleanup(int fd, struct drm_output *output)
{
    if (!output)
        return;

    drmModeAtomicFree(output->req);

    for (int i = 0; i < DRM_BUF_COUNT; i++)
        drm_destroy_buf(fd, &output->bufs[i]);

    drm_object_fini(&output->plane);
    drm_object_fini(&output->crtc);
    drm_object_fini(&output->connector);

    drmModeDestroyPropertyBlob(fd, output->mode_blob_id);

    if (output->saved_crtc)
        drmModeFreeCrtc(output->saved_crtc);

    free(output);
}
