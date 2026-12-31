#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Sign an Android boot image with an AVB 1.0 BootSignature, counting the QCDT.

AOSP 5.1's boot_signer measures header + kernel + ramdisk + second and truncates the
rest, which drops a QCDT (dt_size) table. The KYF31's stock boot image is signed over
header + kernel + ramdisk + second + dt, and its aboot verifies that length, so an image
with a QCDT has to be signed the same way. The signature layout follows AOSP:

  BootSignature ::= SEQUENCE {
      formatVersion INTEGER (1), certificate Certificate,
      algorithmIdentifier SEQUENCE { sha256WithRSAEncryption },
      authenticatedAttributes SEQUENCE { target PrintableString, length INTEGER },
      signature OCTET STRING }

  signature = RSA-SHA256(image[0:length] || DER(authenticatedAttributes))

Usage: avb1_sign.py IN.img /boot|/recovery KEY.pk8 CERT.x509.pem OUT.img
"""
import struct
import subprocess
import sys
import tempfile

SHA256_RSA_ALGID = bytes.fromhex("300b06092a864886f70d01010b")  # as AOSP writes it: no NULL parameters


def der_len(n):
    if n < 0x80:
        return bytes([n])
    b = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(b)]) + b


def der(tag, body):
    return bytes([tag]) + der_len(len(body)) + body


def der_int(v):
    b = v.to_bytes(max(1, (v.bit_length() + 8) // 8), "big")
    return der(0x02, b)


def signable_length(img):
    magic, ksz, _, rsz, _, ssz, _, _, ps, dtsz = struct.unpack("<8s10I", img[:48])[:10]
    if magic != b"ANDROID!":
        sys.exit("not an Android boot image")
    al = lambda x: (x + ps - 1) // ps * ps
    return ps + al(ksz) + al(rsz) + al(ssz) + al(dtsz)


def main():
    src, target, key, cert, out = sys.argv[1:6]
    img = open(src, "rb").read()
    length = signable_length(img)
    if length > len(img):
        img = img.ljust(length, b"\0")
    body = img[:length]

    attrs = der(0x30, der(0x13, target.encode()) + der_int(length))
    cert_der = subprocess.run(["openssl", "x509", "-in", cert, "-outform", "DER"],
                              check=True, capture_output=True).stdout
    with tempfile.NamedTemporaryFile() as kf, tempfile.NamedTemporaryFile() as mf:
        pem = subprocess.run(["openssl", "pkcs8", "-inform", "DER", "-nocrypt", "-in", key],
                             check=True, capture_output=True).stdout
        kf.write(pem)
        kf.flush()
        mf.write(body + attrs)
        mf.flush()
        sig = subprocess.run(["openssl", "dgst", "-sha256", "-sign", kf.name, mf.name],
                             check=True, capture_output=True).stdout

    bootsig = der(0x30, der_int(1) + cert_der + SHA256_RSA_ALGID + attrs + der(0x04, sig))
    open(out, "wb").write(body + bootsig)
    print("signed %s over %d bytes (dt included), %d-byte signature, %d bytes total"
          % (target, length, len(bootsig), length + len(bootsig)))


if __name__ == "__main__":
    main()
