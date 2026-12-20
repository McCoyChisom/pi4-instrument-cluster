SUMMARY = "System configuration for the Pi 4 instrument-cluster image"
DESCRIPTION = "Persistent, size-limited journald logging; the vcan0 virtual \
bench bus (systemd-networkd); key-only SSH."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = " \
    file://10-pi4-cluster-journald.conf \
    file://80-vcan0.netdev \
    file://80-vcan0.network \
    file://vcan.conf \
    file://10-pi4-cluster-sshd.conf \
"

S = "${UNPACKDIR}"

inherit allarch

do_install() {
    install -d ${D}${sysconfdir}/systemd/journald.conf.d
    install -m 0644 ${UNPACKDIR}/10-pi4-cluster-journald.conf ${D}${sysconfdir}/systemd/journald.conf.d/10-pi4-cluster.conf
    # /var/log/journal itself comes from the systemd package, because the
    # distro keeps /var/log on the SD card instead of a tmpfs.

    install -d ${D}${sysconfdir}/systemd/network
    install -m 0644 ${UNPACKDIR}/80-vcan0.netdev ${UNPACKDIR}/80-vcan0.network ${D}${sysconfdir}/systemd/network/

    install -d ${D}${sysconfdir}/modules-load.d
    install -m 0644 ${UNPACKDIR}/vcan.conf ${D}${sysconfdir}/modules-load.d/vcan.conf

    install -d ${D}${sysconfdir}/ssh/sshd_config.d
    install -m 0644 ${UNPACKDIR}/10-pi4-cluster-sshd.conf ${D}${sysconfdir}/ssh/sshd_config.d/10-pi4-cluster.conf
}

FILES:${PN} = " \
    ${sysconfdir}/systemd/journald.conf.d \
    ${sysconfdir}/systemd/network \
    ${sysconfdir}/modules-load.d \
    ${sysconfdir}/ssh/sshd_config.d \
"
