"""Generate Windows .res records for lld without an external resource compiler."""
from pathlib import Path
from struct import pack, unpack_from

def aligned(data):
    return data + bytes(-len(data) % 4)

def ident(value):
    if isinstance(value, int):
        return pack("<HH", 65535, value)
    return (value + "\0").encode("utf-16le")

def record(kind, name, data):
    keys = aligned(ident(kind) + ident(name))
    return (pack("<II", len(data), len(keys)+24) + keys +
            pack("<IHHII", 0, 0x1030 if kind else 0, 0, 0, 0) + aligned(data))

def language(p):
    if p.stem == "_template":
        return p.read_bytes()
    return b"\n".join(line for line in p.read_bytes().splitlines() if b" = " in line)

def write_resources(target):
    out = bytearray(record(0,0,b""))
    out += record(24,1,Path("res/app.manifest").read_bytes())
    langs = b"".join(b"@file " + p.stem.encode() + b"\n" + language(p) + b"\n"
                     for p in sorted(Path("lang").glob("*.txt")))
    out += record(10,"LANGS",langs)
    ico = Path("res/icon.ico").read_bytes()
    group = bytearray(ico[:6])
    count = 0
    for i in range(unpack_from("<H",ico,4)[0]):
        start = 6 + i*16
        # The native window and Explorer use small icon sizes.
        if not 0 < ico[start] <= 64: continue
        count += 1
        length, offset = unpack_from("<II",ico,start+8)
        out += record(3,i+1,ico[offset:offset+length])
        group += ico[start:start+12] + pack("<H",i+1)
    group[4:6] = pack("<H",count)
    out += record(14,1,group)
    out += record(5,101,manager_dialog())
    target.write_bytes(out)

def manager_dialog():
    # DLGTEMPLATE uses dialog units so the shell scales controls with the font.
    tab, border, scroll = 0x10000, 0x800000, 0x200000
    button, edit, label, listing, combo = 128,129,130,131,133
    action = tab | 11  # BS_OWNERDRAW
    items = [
        (label,100,13,9,116,21,"Devices",13),
        (button,101,134,9,65,20,"Scan now",action),
        (listing,103,11,34,190,160,"",tab|scroll|1|0x100|0x10|0x40),
        (button,114,12,202,90,21,"New device",action),
        (button,102,107,202,93,21,"Pair Bluetooth",action),
        (label,116,227,8,208,52,"",13),
        (label,104,228,62,207,20,"",0x80),
        (label,105,228,86,205,12,"Name",0),
        (edit,106,228,99,207,18,"",tab|border|0x80),
        (button,115,228,121,207,14,"Show on the taskbar",tab|3),
        (label,109,228,141,114,12,"Link to",0),
        (combo,110,228,153,123,100,"",tab|scroll|3),
        (button,111,355,152,38,18,"Link",action),
        (button,112,396,152,39,18,"Unlink",action),
        (label,113,228,174,207,24,"Link only connections of the same device. Its best available reading will be used.",0),
        (button,108,228,202,57,21,"Remove",action),
        (button,2,308,202,60,21,"Close",action),
        (button,107,374,202,61,21,"Save",action),
    ]
    data = pack("<IIHhhhh",0x80C808C0,0,len(items),0,0,450,234)
    data += bytes(4)+ident("battery-hub-Lite")+pack("<H",10)+ident("Segoe UI")
    for kind,num,x,y,w,h,text,style in items:
        data = aligned(data)+pack("<IIhhhhH",0x50000000|style,0,x,y,w,h,num)
        data += ident(kind)+ident(text)+bytes(2)
    return data
