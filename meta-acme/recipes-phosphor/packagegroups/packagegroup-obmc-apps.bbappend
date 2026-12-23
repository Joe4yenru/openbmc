# phosphor-fan-monitor belongs to the phosphor-fan stack, which acme-bmc
# replaces with phosphor-pid-control.
RDEPENDS:${PN}-fan-control:remove:acme-bmc = "phosphor-fan-monitor"
