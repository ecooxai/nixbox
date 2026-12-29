#!/usr/bin/env python3
# zipalign: copies a zip so that what is stored uncompressed starts at a multiple of 4.
import sys, zipfile, shutil
i = zipfile.ZipFile(sys.argv[1]); o = zipfile.ZipFile(sys.argv[2], 'w')
for n in i.infolist():
    z = zipfile.ZipInfo(n.filename, (2008, 1, 1, 0, 0, 0)); z.compress_type = n.compress_type; z.external_attr = n.external_attr; z.file_size = n.file_size
    if n.compress_type == zipfile.ZIP_STORED:
        at = o.fp.tell() + 30 + len(n.filename.encode()); pad = -(at + 4) % 16384; z.extra = b'\x35\xd9' + pad.to_bytes(2, 'little') + bytes(pad)
    with i.open(n) as a, o.open(z, 'w') as b: shutil.copyfileobj(a, b, 1 << 20)
o.close()
