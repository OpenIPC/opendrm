/*
 * opendrm.h - OpenDRM: Linux DRM/KMS abstraction for embedded display output.
 *
 * Provides a clean API to enumerate connectors, select modes, allocate
 * framebuffers, and perform atomic KMS commits on any Linux DRM device.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef OPENDRM_H
#define OPENDRM_H

#include <stdbool.h>
#include <stdint.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

/* Number of framebuffers to allocate per output (double-buffering). */
#define DRM_BUF_COUNT 2

/* --------------------------------------------------------------------------
 * Low-level DRM object wrapper
 * -------------------------------------------------------------------------- */

/**
 * drm_object - wraps a DRM object and its cached property list.
 */
struct drm_object {
    drmModeObjectProperties *props;
    drmModePropertyRes     **props_info;
    uint32_t                 id;
};

/* --------------------------------------------------------------------------
 * Framebuffer descriptor
 * -------------------------------------------------------------------------- */

/**
 * drm_buf - a single dumb framebuffer backed by mmap.
 */
struct drm_buf {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t size;
    uint32_t handle;
    uint8_t *map;
    uint32_t fb;
};

/* --------------------------------------------------------------------------
 * Display output
 * -------------------------------------------------------------------------- */

/**
 * drm_output - represents one active KMS output pipeline:
 *   connector → CRTC → plane → framebuffer.
 */
struct drm_output {
    struct drm_object connector;
    struct drm_object crtc;
    struct drm_object plane;

    drmModeCrtc     *saved_crtc;
    drmModeModeInfo  mode;
    uint32_t         mode_blob_id;
    uint32_t         crtc_index;

    drmModeAtomicReq *req;

    /* Double-buffered framebuffers */
    struct drm_buf bufs[DRM_BUF_COUNT];
    unsigned int   buf_idx; /* index of the buffer currently being drawn into */
};

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/**
 * drm_open() - Open a DRM device node and verify required capabilities.
 *
 * @path:  Device node path, e.g. "/dev/dri/card0".
 * @fd:    Output: file descriptor for the opened device.
 *
 * Returns 0 on success, negative errno on failure.
 */
int drm_open(const char *path, int *fd);

/**
 * drm_close() - Close a DRM device file descriptor.
 */
void drm_close(int fd);

/**
 * drm_list_modes() - Print all available display modes to stdout.
 *
 * Enumerates connected connectors and prints each unique resolution/refresh
 * combination in the format "WxH@R".
 *
 * @fd: Open DRM device file descriptor.
 */
void drm_list_modes(int fd);

/**
 * drm_prepare() - Set up the first connected output that supports @format.
 *
 * Selects a mode matching @width×@height@vrefresh (or the preferred mode if
 * 0 is passed for all three), allocates framebuffers, and returns a fully
 * initialised drm_output ready for rendering.
 *
 * @fd:        Open DRM device file descriptor.
 * @width:     Desired horizontal resolution (0 = use preferred mode).
 * @height:    Desired vertical resolution   (0 = use preferred mode).
 * @vrefresh:  Desired refresh rate in Hz    (0 = use preferred mode).
 * @format:    DRM fourcc pixel format for the plane (e.g. DRM_FORMAT_ARGB8888).
 *
 * Returns a newly allocated drm_output on success, NULL on failure.
 * The caller must release resources with drm_cleanup().
 */
struct drm_output *drm_prepare(int fd,
                               uint16_t width, uint16_t height,
                               uint32_t vrefresh,
                               uint32_t format);

/**
 * drm_commit() - Perform an atomic KMS commit to display @buf on @output.
 *
 * The first call also triggers an initial modeset (ALLOW_MODESET flag).
 *
 * @fd:     Open DRM device file descriptor.
 * @output: Prepared output returned by drm_prepare().
 * @buf:    Framebuffer to display (must belong to @output).
 *
 * Returns 0 on success, negative errno on failure.
 */
int drm_commit(int fd, struct drm_output *output, struct drm_buf *buf);

/**
 * drm_cleanup() - Release all resources associated with @output.
 *
 * Destroys framebuffers, frees DRM objects, and frees the structure itself.
 *
 * @fd:     Open DRM device file descriptor.
 * @output: Output to destroy (must not be used after this call).
 */
void drm_cleanup(int fd, struct drm_output *output);

/* --------------------------------------------------------------------------
 * Internal helpers (used by drm.c; exposed for testing)
 * -------------------------------------------------------------------------- */

int64_t drm_get_property_value(int fd, drmModeObjectPropertiesPtr props,
                               const char *name);

void drm_get_object_properties(int fd, struct drm_object *obj, uint32_t type);

int drm_set_object_property(drmModeAtomicReq *req, struct drm_object *obj,
                            const char *name, uint64_t value);

void drm_object_fini(struct drm_object *obj);

int drm_create_buf(int fd, struct drm_buf *buf);

void drm_destroy_buf(int fd, struct drm_buf *buf);

#endif /* OPENDRM_H */
