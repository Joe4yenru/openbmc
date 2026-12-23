FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"

SRC_URI:append:acme-bmc = " \
    file://acme-thermal-failsafe.conf \
    file://acme-thermal-rearm.service \
    "

# acme-bmc only has hwmon temperature sensors. In particular fansensor is
# left out because acme-fansim owns the fan_tach objects.
PACKAGECONFIG:acme-bmc = "hwmontempsensor"

SYSTEMD_SERVICE:${PN}:append:acme-bmc = " acme-thermal-rearm.service"

FILES:${PN}:append:acme-bmc = " \
    ${systemd_system_unitdir}/xyz.openbmc_project.hwmontempsensor.service.d/acme-thermal-failsafe.conf \
    "

do_install:append:acme-bmc() {
    install -D -m 0644 ${UNPACKDIR}/acme-thermal-failsafe.conf \
        ${D}${systemd_system_unitdir}/xyz.openbmc_project.hwmontempsensor.service.d/acme-thermal-failsafe.conf
    install -D -m 0644 ${UNPACKDIR}/acme-thermal-rearm.service \
        ${D}${systemd_system_unitdir}/acme-thermal-rearm.service
}
