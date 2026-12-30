# FRITZ!Box 5490 FPGA

The standard Xilinx SPI FPGA manager loads a serial bitstream through spi-gpio
using GPIOs described in the board's device tree. The separate `fritz5490-sff-firmware` package supplies the AVM bitstream.

Place the matching, unmodified AVM `bitfile.bit` at
`/lib/firmware/avm/fritz5490-fpga.bit`. The init service loads it at boot if
present, unless `fritz5490-sff-init` is installed. In that case the SFF
service loads it after starting the DECT chip and FPGA clock. To load it manually without rebooting:

```sh
# If fritz5490-sff-init is installed, use its service instead.
/etc/init.d/fritz5490-sff start
cat /sys/class/fpga_manager/fpga*/state
```

For another firmware file beneath `/lib/firmware`, write its relative name to
`/sys/bus/spi/drivers/xlnx-slave-spi/*/firmware`. The sysfs write returns
an error if loading fails. A successful write and a high DONE GPIO confirm configuration; this does not
verify operation of the FPGA design or initialise its PCM interface.
