#!/usr/bin/env python3
"""Makes src/font_data.h from Bricolage Grotesque (variable, SIL OFL 1.1): needs fonttools.
   make_font.py BricolageGrotesque[opsz,wdth,wght].ttf > src/font_data.h"""
import io, sys
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
print("/* Bricolage Grotesque (SIL OFL 1.1, assets/BricolageGrotesque-OFL.txt), two instances, ASCII only. Made by tools/make_font.py */\n#pragma once")
for name, axes in (("font_display", dict(opsz=48, wght=800, wdth=75)), ("font_text", dict(opsz=20, wght=600, wdth=78))):
    f = instantiateVariableFont(TTFont(sys.argv[1]), axes)
    o = subset.Options(); o.hinting = False
    s = subset.Subsetter(o); s.populate(unicodes=range(32, 127)); s.subset(f)
    b = io.BytesIO(); f.save(b); b = b.getvalue()
    print("static const unsigned char %s[%d] = {" % (name, len(b)))
    print("\n".join(",".join(map(str, b[i:i + 32])) + "," for i in range(0, len(b), 32)) + "\n};")
