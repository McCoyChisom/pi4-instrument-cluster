SUMMARY = "The implementation of SOME/IP (COVESA vsomeip)"
DESCRIPTION = "vsomeip implements SOME/IP (Scalable service-Oriented MiddlewarE over IP). \
Pinned to the release used and tested by pi4-instrument-cluster."
HOMEPAGE = "https://github.com/COVESA/vsomeip"
SECTION = "net"

LICENSE = "MPL-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=9741c346eef56131163e13b9db1241b3"

# Tag 3.7.6. meta-networking ships 3.5.11; this layer pins the version the
# service was developed and tested against.
SRC_URI = "git://github.com/COVESA/vsomeip.git;protocol=https;branch=master;nobranch=1 \
           file://0001-Fix-pkgconfig-dir-for-multilib.patch \
          "
SRCREV = "4187431d2815bd351845a09d01aa85b2a3163cab"

COMPATIBLE_HOST:libc-musl = "null"

DEPENDS = "boost"

inherit cmake pkgconfig

EXTRA_OECMAKE = " \
    -DINSTALL_LIB_DIR:PATH=${baselib} \
    -DINSTALL_CMAKE_DIR:PATH=${baselib}/cmake/vsomeip3 \
    -DENABLE_SIGNAL_HANDLING=1 \
    -DDISABLE_DLT=ON \
"

# Upstream builds with -Werror; a newer compiler or Boost than upstream CI
# (here Boost 1.90) must not turn deprecation warnings into a failed image.
do_configure:prepend() {
    sed -i -e 's/ -Werror / /' ${S}/CMakeLists.txt
}

do_install:append() {
    # Upstream installs its example configurations to ${prefix}/etc/vsomeip.
    # The cluster ships its own configuration in /etc/cluster, so drop them.
    rm -rf ${D}${prefix}/etc
    # bindir stays empty because the example tools are not built.
    if [ -d ${D}${bindir} ]; then
        rmdir --ignore-fail-on-non-empty ${D}${bindir}
    fi
}

INSANE_SKIP:${PN} += "32bit-time"
