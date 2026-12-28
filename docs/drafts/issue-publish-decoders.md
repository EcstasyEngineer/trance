# To do: see whether the Blood VP8 and VP9 decoders are worth publishing

While rebuilding trance in [Blood](https://github.com/anomalyco/blood) we wrote VP8 and VP9 (profile 0) decoders in it.
Together they add about 131 KB to a program, against 1.3 MB for libvpx, use no C, and match libvpx byte for byte on every
stream its encoder produced in testing. They are 1.5 to 2.4 times slower than libvpx; the aim is 1.2 or better first.

- [ ] Reach the speed target
- [ ] Independent review of the code and of the claims above
- [ ] Try real footage, not only made-up clips
- [ ] Settle credit and licence: the format's constant tables were read from Blood's and libvpx's own data
- [ ] Decide the form. Blood does not take outside pull requests, so probably a package in its own repository
- [ ] Publish, or write down why not
