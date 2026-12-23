FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"
SRC_URI:append:acme-bmc = " file://acme-bmc.json"

do_install:append:acme-bmc() {
    install -d ${D}${datadir}/entity-manager/configurations
    install -m 0444 ${UNPACKDIR}/acme-bmc.json ${D}${datadir}/entity-manager/configurations
}
