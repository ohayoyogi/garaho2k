// SPDX-License-Identifier: MIT OR Apache-2.0
fn main() {
    // The Debian cross compiler otherwise searches its own older libc before
    // the phone sysroot, even when --sysroot is supplied by the environment.
    if std::env::var("TARGET").as_deref() == Ok("armv7-unknown-linux-gnueabihf")
        && std::path::Path::new("/sysroot/usr/lib/arm-linux-gnueabihf/libc.so").exists()
    {
        println!("cargo:rustc-link-search=native=/sysroot/usr/lib/arm-linux-gnueabihf");
    }
}
