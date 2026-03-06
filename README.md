# opendrm

OpenDRM is a lightweight C library and command-line utility providing a clean
Linux DRM/KMS abstraction for embedded display output on OpenIPC devices.

It is designed to be used in projects that need to present video or OSD
overlays directly on a framebuffer output (HDMI, LVDS, DSI, …) without
running a full desktop compositor, using the kernel's atomic KMS API.

## Features

- Opens any Linux DRM device and negotiates required capabilities
- Enumerates connectors, CRTCs and planes
- Selects the best matching display mode (or the preferred mode by default)
- Allocates double-buffered dumb framebuffers (ARGB8888)
- Performs atomic KMS commits for tear-free display updates
- Simple CLI for device inspection and mode listing

## Requirements

- Linux kernel with atomic KMS support (`DRM_CLIENT_CAP_ATOMIC`)
- libdrm (≥ 2.4)
- CMake ≥ 3.10
- C99-compatible compiler (gcc or clang)

## Building

```sh
mkdir build && cd build
cmake ..
make
```

The build produces:

| Artifact        | Description                              |
|-----------------|------------------------------------------|
| `opendrm`       | Command-line utility                     |
| `libopendrm_lib.a` | Static library for use in other projects |
| `src/opendrm.h`     | Public header                            |

## Installation

```sh
sudo make install
```

This installs the `opendrm` binary to `/usr/local/bin` and the library /
header to `/usr/local/lib` and `/usr/local/include/opendrm`.

## CLI usage

```
opendrm [options] <command>

Commands:
  list        List available display modes
  info        Show DRM connector/CRTC/plane information

Options:
  -d <device> DRM device node (default: /dev/dri/card0)
  -h          Show this help
```

### Examples

List all modes on the default device:

```sh
opendrm list
```

Show device topology for a specific card:

```sh
opendrm -d /dev/dri/card1 info
```

## Library API

```c
#include <opendrm/opendrm.h>

int  drm_open(const char *path, int *fd);
void drm_close(int fd);

void drm_list_modes(int fd);

struct drm_output *drm_prepare(int fd,
                               uint16_t width, uint16_t height,
                               uint32_t vrefresh,
                               uint32_t format);

int  drm_commit(int fd, struct drm_output *output, struct drm_buf *buf);
void drm_cleanup(int fd, struct drm_output *output);
```

See [`src/opendrm.h`](src/opendrm.h) for the full API documentation.

## Integration

Link against `libopendrm_lib.a` and include `<opendrm/opendrm.h>`:

```cmake
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBDRM REQUIRED libdrm)

add_subdirectory(opendrm)
target_link_libraries(myapp PRIVATE opendrm_lib)
```

## License

MIT — see [LICENSE](LICENSE).
