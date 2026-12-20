SUMMARY = "Raspberry Pi 4 instrument-cluster bench image"
DESCRIPTION = "systemd image with the cluster core, Qt/QML display (EGLFS/KMS), \
SOME/IP diagnostics service, the vcan0 bench bus and key-only SSH."
LICENSE = "MIT"

inherit core-image extrausers

IMAGE_FEATURES += "ssh-server-openssh"

IMAGE_INSTALL = " \
    packagegroup-core-boot \
    instrument-cluster \
    pi4-cluster-system \
    kernel-module-vcan \
    kernel-module-can-raw \
    can-utils \
    iproute2 \
    ${CORE_IMAGE_EXTRA_INSTALL} \
"
IMAGE_LINGUAS = ""

# SD-card image (xz, which Raspberry Pi Imager, balenaEtcher and bmaptool all
# read) plus a block map for bmaptool; nothing else.
IMAGE_FSTYPES = "wic.xz wic.bmap"
# Room for logs and bench data beyond the packages themselves.
IMAGE_ROOTFS_EXTRA_SPACE = "524288"

# --- Access ------------------------------------------------------------------
# No passwords are baked into the image. Root has no usable password, so
# console and SSH logins need one of these, set in your kas/local config:
#
#   CLUSTER_SSH_AUTHORIZED_KEYS_FILE = "/home/me/.ssh/id_ed25519.pub"
#       public key(s) copied to /root/.ssh/authorized_keys (key-only SSH)
#   CLUSTER_ROOT_PASSWORD_HASH = "<output of: openssl passwd -6>"
#       optional console password, given only as a SHA-512 crypt hash
CLUSTER_SSH_AUTHORIZED_KEYS_FILE ??= ""
CLUSTER_ROOT_PASSWORD_HASH ??= ""

do_rootfs[file-checksums] += "${@'%s:True' % d.getVar('CLUSTER_SSH_AUTHORIZED_KEYS_FILE') if d.getVar('CLUSTER_SSH_AUTHORIZED_KEYS_FILE') else ''}"

ROOTFS_POSTPROCESS_COMMAND += "pi4_cluster_install_ssh_keys"
pi4_cluster_install_ssh_keys () {
    keys="${CLUSTER_SSH_AUTHORIZED_KEYS_FILE}"
    if [ -n "$keys" ]; then
        [ -r "$keys" ] || bbfatal "CLUSTER_SSH_AUTHORIZED_KEYS_FILE=$keys is not readable"
        if grep -q "PRIVATE KEY" "$keys"; then
            bbfatal "CLUSTER_SSH_AUTHORIZED_KEYS_FILE must be a public key (.pub), not a private key"
        fi
        install -d -m 0700 ${IMAGE_ROOTFS}${ROOT_HOME}/.ssh
        install -m 0600 "$keys" ${IMAGE_ROOTFS}${ROOT_HOME}/.ssh/authorized_keys
    else
        bbwarn "No CLUSTER_SSH_AUTHORIZED_KEYS_FILE set: the image has no SSH login. See docs/yocto-image.md."
    fi
}

EXTRA_USERS_PARAMS = "${@ "usermod -p '%s' root;" % d.getVar('CLUSTER_ROOT_PASSWORD_HASH').replace('$', '\\$') if d.getVar('CLUSTER_ROOT_PASSWORD_HASH') else ''}"
