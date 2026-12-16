#!/usr/bin/env python3
"""Bettet bridge/bridge.py und bridge/install.sh in die Firmware ein (src/bridge_files.h).
Nach jeder Änderung an der Bridge ausführen: python3 tools/gen_bridge_header.py"""
import os
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def raw(name, path, delim):
    txt = open(os.path.join(root, path), encoding="utf-8").read()
    assert ")" + delim + '"' not in txt
    return 'static const char %s[] PROGMEM = R"%s(%s)%s";\n' % (name, delim, txt, delim)
out = "#pragma once\n// automatisch erzeugt von tools/gen_bridge_header.py – nicht von Hand bearbeiten\n#include <Arduino.h>\n"
import re
ver = re.search(r'^VERSION = "([^"]+)"', open(os.path.join(root, "bridge/bridge.py"), encoding="utf-8").read(), re.M).group(1)
out += '#define BRIDGE_VERSION "%s"\n' % ver
out += raw("BRIDGE_PY", "bridge/bridge.py", "BRPY")
out += raw("BRIDGE_INSTALL", "bridge/install.sh", "BRSH")
open(os.path.join(root, "src/bridge_files.h"), "w", encoding="utf-8").write(out)
print("src/bridge_files.h geschrieben")
