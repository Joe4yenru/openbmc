SUMMARY = "ACME virtual fans"
DESCRIPTION = "Simulates two PWM controlled fans on D-Bus so that fan control \
can be exercised on QEMU, which does not model fans."
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COREBASE}/meta/files/common-licenses/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"
DEPENDS = "boost sdbusplus systemd"
PV = "1.0"

SRC_URI = "file://source"
S = "${UNPACKDIR}/source"

SYSTEMD_SERVICE:${PN} = "xyz.openbmc_project.AcmeFanSim.service"

inherit meson pkgconfig systemd

# The unit tests run on the build host, see docs/tutorial.md.
EXTRA_OEMESON = "-Dtests=disabled"
