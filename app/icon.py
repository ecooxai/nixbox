#!/usr/bin/env python3
"""icon.py icon_front.xml TEXT: puts a mark such as DEV at the bottom right of the icon, for the apps that install beside NixBox."""
import sys
LETTERS = {'A': 'M0,9l3,-9l3,9M1.2,6h3.6', 'B': 'M0,0v9h3.6a2.4,2.4 0,0 0,0 -4.8h-3.6M0,4.2h3.2a2.1,2.1 0,0 0,0 -4.2h-3.2', 'D': 'M0,0v9h2a4,4 0,0 0,4 -4v-1a4,4 0,0 0,-4 -4z', 'E': 'M5.6,0h-5.6v9h5.6M0,4.4h4.6', 'T': 'M0,0h6M3,0v9', 'V': 'M0,0l3,9l3,-9'}
path, text = sys.argv[1:]; s = open(path).read(); end = '</vector>'; glyph = s.index('  <path android:strokeColor')
w = len(text) * 9 - 3 + 11; x = 83 - w; y = 62   # inside the circle that launchers cut out
mark = f'  <path android:fillColor="#FFB84D" android:pathData="M{x + 6},{y}h{w - 12}a6,6 0,0 1,6 6v7a6,6 0,0 1,-6 6h-{w - 12}a6,6 0,0 1,-6 -6v-7a6,6 0,0 1,6 -6z"/>\n'
for i, c in enumerate(text):
    mark += f'  <group android:translateX="{x + 5.5 + i * 9}" android:translateY="{y + 5}"><path android:strokeColor="#12293A" android:strokeWidth="2.2" android:strokeLineCap="round" android:strokeLineJoin="round" android:pathData="{LETTERS[c]}"/></group>\n'
s = s[:glyph] + '  <group android:translateY="-12">\n' + s[glyph:s.index(end)] + '  </group>\n' + mark + end + '\n'; open(path, 'w').write(s)
