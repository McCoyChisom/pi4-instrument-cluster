SUMMARY = "Pi 4 instrument cluster: C core, Qt/QML display, SOME/IP service, bench tools"
DESCRIPTION = "Builds the applications from this repository (the same CMake project \
used for development and CI) and installs them with their systemd units."
# The repository does not declare a license yet.
LICENSE = "CLOSED"

# The sources are this repository itself (two levels above the layer), so the
# image always contains the checked-out application code. externalsrc rebuilds
# the recipe whenever a tracked file changes.
inherit externalsrc
EXTERNALSRC = "${PI4_CLUSTER_SRCDIR}"
EXTERNALSRC_BUILD = "${WORKDIR}/build"

SRC_URI = " \
    file://cluster-core.service \
    file://cluster-display.service \
    file://cluster-someip.service \
    file://cluster-ecu-sim.service \
    file://pi4-cluster.default \
"

DEPENDS = "qtbase qtdeclarative qtdeclarative-native vsomeip boost"

inherit qt6-cmake systemd useradd

EXTRA_OECMAKE = " \
    -DCLUSTER_BUILD_DISPLAY=ON \
    -DCLUSTER_BUILD_SOMEIP=ON \
    -DCLUSTER_BUILD_TESTS=OFF \
    -DCLUSTER_WERROR=OFF \
"

do_install:append() {
    install -d ${D}${systemd_system_unitdir}
    for u in cluster-core cluster-display cluster-someip cluster-ecu-sim; do
        install -m 0644 ${UNPACKDIR}/$u.service ${D}${systemd_system_unitdir}/
    done
    install -d ${D}${sysconfdir}/default
    install -m 0644 ${UNPACKDIR}/pi4-cluster.default ${D}${sysconfdir}/default/pi4-cluster
}

PACKAGE_BEFORE_PN = "${PN}-core ${PN}-display ${PN}-someip ${PN}-tools"
ALLOW_EMPTY:${PN} = "1"
RDEPENDS:${PN} = "${PN}-core ${PN}-display ${PN}-someip ${PN}-tools"

FILES:${PN}-core = " \
    ${bindir}/cluster-core ${bindir}/cluster-diag \
    ${systemd_system_unitdir}/cluster-core.service \
    ${sysconfdir}/default/pi4-cluster \
"
CONFFILES:${PN}-core = "${sysconfdir}/default/pi4-cluster"

FILES:${PN}-display = " \
    ${bindir}/cluster-display \
    ${systemd_system_unitdir}/cluster-display.service \
"
RDEPENDS:${PN}-display = "${PN}-core qtbase-plugins qtdeclarative-qmlplugins fontconfig ttf-dejavu-sans"

FILES:${PN}-someip = " \
    ${bindir}/cluster-someip ${bindir}/cluster-someip-client \
    ${sysconfdir}/cluster \
    ${systemd_system_unitdir}/cluster-someip.service \
"
CONFFILES:${PN}-someip = "${sysconfdir}/cluster/vsomeip-cluster.json ${sysconfdir}/cluster/vsomeip-client.json"
RDEPENDS:${PN}-someip = "${PN}-core"

FILES:${PN}-tools = " \
    ${bindir}/ecu-sim ${bindir}/cluster-dump \
    ${systemd_system_unitdir}/cluster-ecu-sim.service \
"

SYSTEMD_PACKAGES = "${PN}-core ${PN}-display ${PN}-someip ${PN}-tools"
SYSTEMD_SERVICE:${PN}-core = "cluster-core.service"
SYSTEMD_SERVICE:${PN}-display = "cluster-display.service"
SYSTEMD_SERVICE:${PN}-someip = "cluster-someip.service"
SYSTEMD_SERVICE:${PN}-tools = "cluster-ecu-sim.service"
# The ECU simulator is a bench aid: installed, but only started on request.
SYSTEMD_AUTO_ENABLE:${PN}-tools = "disable"

# Unprivileged service accounts. "cluster" runs the core and the SOME/IP
# service (they share /run/cluster/core.sock); "cluster-display" runs the UI
# with access to the DRM/KMS and input devices only.
USERADD_PACKAGES = "${PN}-core ${PN}-display"
USERADD_PARAM:${PN}-core = "--system --user-group --home-dir /nonexistent --no-create-home --shell /sbin/nologin cluster"
GROUPADD_PARAM:${PN}-display = "-f -r render; -f -r input"
USERADD_PARAM:${PN}-display = "--system --user-group --groups video,render,input --home-dir /nonexistent --no-create-home --shell /sbin/nologin cluster-display"
