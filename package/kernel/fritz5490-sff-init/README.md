# FRITZ!Box 5490 SFF startup

This package starts the DECT firmware over USIF, enables the 12 MHz FPGA clock,
loads the FPGA using the standard Xilinx SPI FPGA manager, and starts the
15-slot PCM transport. The virtual I2C adapter is registered when the PCM
initialization program closes the device. It is intended for FRITZ!Box 5490
and 5490 Micron only; it is not a DECT telephony service.

The `fritz5490-sff-firmware` dependency installs the following files from
FRITZ!OS 7.31:

* `/lib/firmware/avm/dectfw_firstlevel_441.hex`
* `/lib/firmware/avm/dectfw_secondlevel_441.hex`
* `/lib/firmware/avm/fritz5490-fpga.bit` (the original `bitfile.bit`)

These paths are listed as configuration files for sysupgrade. Missing files
and initialization errors are logged with tag `fritz5490-sff`. To start it on a running system, use `/etc/init.d/fritz5490-sff start`. The service
runs once per boot and waits two seconds between booting the DECT chip and
loading the FPGA.

This package includes openDECTcell's firmware loader and Lantiq chip-control
module from https://github.com/openDECTcell/opendectcell, with FRITZ!Box 5490
board matching added (source commit `c2cceb8ecd2b19bdecf7a94a7f0bdc3e5faf8ada`). FPGA loading uses the separate standard Xilinx SPI
manager, not openDECTcell's FPGA programming implementation. PCM access is
exclusive: a process holding `/dev/tdm-pcm0` prevents SFF reads. The firmware
loader is started without factory calibration data; this setup is for SFF
access and is not sufficient for a DECT base station.
