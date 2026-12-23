FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"

SRC_URI:append:acme-bmc = " \
    file://config.json \
    file://acme-ordering.conf \
    "

# Treat a sensor that is missing from D-Bus as failed (zone enters failsafe)
# instead of refusing to start.
PACKAGECONFIG:append:acme-bmc = " handle-missing-object-paths"

RDEPENDS:${PN}:append:acme-bmc = " acme-fansim"

FILES:${PN}:append:acme-bmc = " \
    ${datadir}/swampd/config.json \
    ${systemd_system_unitdir}/phosphor-pid-control.service.d/acme-ordering.conf \
    "

do_install:append:acme-bmc() {
    install -D -m 0644 ${UNPACKDIR}/config.json ${D}${datadir}/swampd/config.json
    install -D -m 0644 ${UNPACKDIR}/acme-ordering.conf \
        ${D}${systemd_system_unitdir}/phosphor-pid-control.service.d/acme-ordering.conf
}
