# FRITZ!Box 5490 SFF firmware

The three files were extracted from the FRITZ!Box 5490 FRITZ!OS 7.31 image.
They are AVM firmware and are not covered by this package's Makefile license.
The init package depends on this package; the 5490 and 5490 Micron images
therefore include the files automatically. The bitstream comes from
`/lib/modules/bitfile.bit` in that image.

SHA-256:

```
ba060e73d2674c95cc29c5a514e1d0260387acf56e9bc5b233a465ce70aff5fd  dectfw_firstlevel_441.hex
f9226e41644f0f513f1fb2e85646feb9d64ca8f57f1124363252b8a71d5366c2  dectfw_secondlevel_441.hex
e17d79e4819b898c912a30bf9c09e102aa66aeacadfe082684153cdd171b90ef  fritz5490-fpga.bit
```
