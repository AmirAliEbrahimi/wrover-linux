# Build image for wrover-linux: the toolchain, kernel and userland. (The
# ESP-IDF loader is built on the host, with your own ESP-IDF.)
# Same shape as nugget-linux's: Debian, stock crosstool-NG at a release tag,
# and a few edits to it for our target.
FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential git wget ca-certificates flex bison texinfo help2man gawk libtool-bin \
    libncurses-dev unzip rsync bc cpio python3 file xz-utils bzip2 autoconf automake \
    libelf-dev libssl-dev pkgconf genromfs mtd-utils zlib1g-dev less vim-tiny \
    && rm -rf /var/lib/apt/lists/*
RUN useradd -m -s /bin/bash build
USER build
WORKDIR /home/build
# mount points for make-image.sh's named volumes, owned by build
RUN mkdir -p x-tools work src
RUN git clone https://github.com/crosstool-ng/crosstool-ng.git ct-ng-src && cd ct-ng-src && \
    git checkout crosstool-ng-1.29.0 && ./bootstrap && \
    ./configure --prefix=/home/build/ct-ng && make -j$(nproc) && make install
# xtensa FDPIC: the tuple (xtensa-esp32-linux-uclibcfdpic) and uClibc flags
COPY ctng-xtensa-fdpic.sh /tmp/
RUN sh /tmp/ctng-xtensa-fdpic.sh /home/build/ct-ng/share/crosstool-ng
ENV PATH=/home/build/ct-ng/bin:/home/build/x-tools/xtensa-esp32-linux-uclibcfdpic/bin:$PATH
