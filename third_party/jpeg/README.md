# Vendored libjpeg-turbo 8 ABI headers

The host has the libjpeg-turbo runtime shared object (`libjpeg.so.8.2.2`, package
`libjpeg-turbo8` `2.1.5-2ubuntu2`) but no system development package
(`/usr/include/jpeglib.h` absent, no unversioned `libjpeg.so` symlink).  To avoid
a system `apt-get install`, the matching headers were extracted locally from the
official Ubuntu noble package `libjpeg-turbo8-dev_2.1.5-2ubuntu2_amd64.deb`
(`apt-get download libjpeg-turbo8-dev`, SHA-256
`839aec481a9f365c5f1a9e444975f4cc9e944843ff54a849b18161f5be9a963d`) with
`dpkg-deb -x`.  Only the four public headers and the IJG license text are kept:

| file | upstream path | SHA-256 |
|---|---|---|
| `include/jpeglib.h` | `usr/include/jpeglib.h` | `b51cc0cb5ac082465004dc89422ebda439b053fdffbcf6baf8a6336a3288759f` |
| `include/jmorecfg.h` | `usr/include/jmorecfg.h` | `fce3a180e48bb49a5f8f5965a840b34774e7f194a8b3ba9159c7d5d39b347835` |
| `include/jerror.h` | `usr/include/jerror.h` | `cac7d2a363027412fcc06a993623135fb644c70c250a1f8fc5bf0741255212e4` |
| `include/jconfig.h` | `usr/include/x86_64-linux-gnu/jconfig.h` | `685b664e7e55bc32d06f5021785a716bae51fcbfd92693caab0123b9b3934155` |

`jconfig.h` pins `JPEG_LIB_VERSION 80`, `LIBJPEG_TURBO_VERSION 2.1.5`,
`LIBJPEG_TURBO_VERSION_NUMBER 2001005`, `BITS_IN_JSAMPLE 8`,
`WITH_SIMD 1`, `C/D_ARITH_CODING_SUPPORTED 1`, and `MEM_SRCDST_SUPPORTED`
undefined (the memory managers are visible through `JPEG_LIB_VERSION >= 80`).
`shim/BUILD.bazel` links the host runtime with
`-L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8` (no unversioned link name needed).

`LICENSE.ijg` is the upstream IJG `README.ijg` (copyright/legal terms) shipped
by the same package; header copyright notices are retained verbatim.  The
Ubuntu package's full `copyright` file lists the BSD-3-Clause and IJG terms; it
is not copied here, but the source package/version above identifies it.

No static/shared binary from the dev package is committed.
