# SPDX-License-Identifier: MIT
# Exact upstream tags and commits of the archive-reading dependencies (.7z and .rar installs). Their source trees live
# OUTSIDE this repository (DESMM_ARCHIVE_DEPS_DIR); configure refuses a tree whose HEAD is not the pinned commit.
#
#   git clone --depth 1 --branch v3.8.11      https://github.com/libarchive/libarchive.git   libarchive-v3.8.11
#   git clone --depth 1 --branch v1.3.2       https://github.com/madler/zlib.git             zlib-v1.3.2
#   git clone --depth 1 --branch v5.8.4       https://github.com/tukaani-project/xz.git      xz-v5.8.4
#   git clone --depth 1 --branch bzip2-1.0.8  https://github.com/libarchive/bzip2.git       bzip2-1.0.8
set(DESMM_PIN_LIBARCHIVE_DIR     "libarchive-v3.8.11")
set(DESMM_PIN_LIBARCHIVE_COMMIT  "03036ffa409a2aa1c5bbad35be2202641a040fda")
set(DESMM_PIN_ZLIB_DIR           "zlib-v1.3.2")
set(DESMM_PIN_ZLIB_COMMIT        "da607da739fa6047df13e66a2af6b8bec7c2a498")
set(DESMM_PIN_XZ_DIR             "xz-v5.8.4")
set(DESMM_PIN_XZ_COMMIT          "d3e650e63c110e830fd5391e7f8b45df0b91d3da")
set(DESMM_PIN_BZIP2_DIR          "bzip2-1.0.8")
set(DESMM_PIN_BZIP2_COMMIT       "6a8690fc8d26c815e798c588f796eabe9d684cf0")
