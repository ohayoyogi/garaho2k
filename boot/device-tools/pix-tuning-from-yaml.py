#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Turn a libcamera soft ISP tuning file (Awb colourGains, Ccm ccms) into the plain table
kyf31-pixcam reads for the VFE32 pixel path:
    awb <ct> <r_gain> <b_gain>
    ccm <ct> <m00> ... <m22>
  pix-tuning-from-yaml.py ov8858.yaml > pix-tuning.txt
"""
import sys
import yaml

t = yaml.safe_load(open(sys.argv[1]))
for alg in t["algorithms"]:
    for name, a in alg.items():
        if name == "Awb":
            for g in a.get("colourGains", []):
                print("awb %d %.5f %.5f" % (g["ct"], g["gains"][0], g["gains"][1]))
        if name == "Ccm":
            for c in a.get("ccms", []):
                print("ccm %d %s" % (c["ct"], " ".join("%.5f" % v for v in c["ccm"])))
