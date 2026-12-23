FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"
SRC_URI:append:acme-bmc = " file://0001-ARM-dts-aspeed-Add-ACME-BMC.patch"
