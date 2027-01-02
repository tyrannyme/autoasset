"""An app's icon for each system. Finished files are taken byte for byte, because a drawing for 16 dots isn't the big one
made smaller. Without them every size is made from icon.png."""
from pathlib import Path
import shutil
import struct
import subprocess
import zlib

SIGN = b'\x89PNG\r\n\x1a\n'
# Apple's icons leave this much of their square empty on each side, so that all look equally big in the Dock.
MARGIN = 100/1024


def finished(src):
    """Whether the app brings its own, which then have to be complete: one soft icon among them is easily missed."""
    wanted = [src/'icon.ico', src/'icon.icns', src/'icon/256.png']
    missing = [str(p.relative_to(src)) for p in wanted if not p.is_file()]
    if len(missing) == 3 and not (src/'icon').exists():
        if not (src/'icon.png').is_file():
            raise SystemExit('Supply icon.png, or the finished icon.ico, icon.icns and icon/256.png')
        return False
    if missing:
        raise SystemExit('Finished icons come together. Supply '+' and '.join(missing)+' too')
    if (src/'icon.ico').read_bytes()[:4] != b'\0\0\1\0':
        raise SystemExit('icon.ico is no Windows icon')
    check_icns((src/'icon.icns').read_bytes())
    for path in (src/'icon').iterdir():
        size = int(path.stem) if path.suffix == '.png' and path.stem.isdecimal() and path.stem[0] != '0' else 0
        if not size or path.read_bytes()[:24] != SIGN+b'\0\0\0\rIHDR'+struct.pack('>II', size, size):
            raise SystemExit(f'icon/{path.name} must be a square PNG with its size as its name, such as 256.png')
    return True


def check_icns(data):
    at = 8
    if data[:4] != b'icns' or struct.unpack_from('>I', data, 4)[0] != len(data):
        raise SystemExit('icon.icns is no Mac icon')
    while at < len(data):
        kind, size = struct.unpack_from('>4sI', data, at) if len(data)-at >= 8 else (b'', 0)
        if size < 8 or at+size > len(data):
            raise SystemExit('icon.icns is damaged')
        # Apple's own tools write ic04 and ic05 for these sizes. A PNG under the old names is noise on the screen.
        if kind in (b'icp4', b'icp5') and data[at+8:at+16] == SIGN:
            raise SystemExit(f'icon.icns has a PNG in {kind.decode()}, which macOS shows as noise. Make it with iconutil')
        at += size


def linux(src, folder):
    """Fill a folder with SIZE.png for the menu. The desktop looks for nothing above 512."""
    folder.mkdir()
    if finished(src):
        for path in (src/'icon').iterdir():
            if int(path.stem) <= 512:
                shutil.copyfile(path, folder/path.name)
    else:
        subprocess.run(['magick', src/'icon.png', '-resize', '256x256', '-background', 'none', '-gravity', 'center',
                        '-extent', '256x256', folder/'256.png'], check=True)


def windows(src, menu, target):
    if finished(src):
        shutil.copyfile(src/'icon.ico', target)
    else:
        subprocess.run(['magick', menu, '-define', 'icon:auto-resize=256,128,64,48,32,16', target], check=True)


def mac(src, target, temp):
    if finished(src):
        shutil.copyfile(src/'icon.icns', target)
        return
    icons = temp/'App.iconset'
    icons.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale, suffix in [(1, ''), (2, '@2x')]:
            edge = scale*size
            inner = edge-2*round(edge*MARGIN)
            path = icons/f'icon_{size}x{size}{suffix}.png'
            subprocess.run(['sips', '-z', str(inner), str(inner), src/'icon.png', '--out', path], check=True, stdout=subprocess.DEVNULL)
            path.write_bytes(pad(path.read_bytes(), edge))
    subprocess.run(['iconutil', '-c', 'icns', icons, '-o', target], check=True)


def pad(data, edge):
    """Put a PNG in the middle of an empty square. A Mac has no tool for that which keeps the rest see-through."""
    if data[:8] != SIGN:
        raise SystemExit('icon.png became no PNG')
    chunks, at = [], 8
    while at < len(data):
        size, kind = struct.unpack_from('>I4s', data, at)
        chunks.append((kind, data[at+8:at+8+size]))
        at += size+12
    w, h, depth, color, _, _, laced = struct.unpack('>IIBBBBB', chunks[0][1])
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(color)
    if depth not in (8, 16) or not channels or laced or w > edge or h > edge:
        raise SystemExit('icon.png needs 8 or 16 bits for each colour')
    wide, step = depth//8, depth//8*channels
    raw = zlib.decompress(b''.join(body for kind, body in chunks if kind == b'IDAT'))
    line, rows, above = w*step, [], bytes(w*step)
    parts = dict(chunks)
    shade = parts.get(b'tRNS', b'')+b'\xff'*256
    palette = [parts[b'PLTE'][3*i:3*i+3]+shade[i:i+1] for i in range(len(parts.get(b'PLTE', b''))//3)]
    for y in range(h):
        kind, row = raw[y*(line+1)], bytearray(raw[y*(line+1)+1:(y+1)*(line+1)])
        for i in range(line):
            a = row[i-step] if i >= step else 0
            b = above[i]
            c = above[i-step] if i >= step else 0
            if kind == 1: row[i] = (row[i]+a) & 255
            elif kind == 2: row[i] = (row[i]+b) & 255
            elif kind == 3: row[i] = (row[i]+(a+b)//2) & 255
            elif kind == 4:
                p = a+b-c
                row[i] = (row[i]+min((a, b, c), key=lambda x: abs(p-x))) & 255
        above = row
        if color == 3:          # a palette
            row = b''.join(palette[i] for i in row)
        elif color in (0, 2):   # no transparency yet
            solid, colors = b'\xff'*wide, channels*wide
            row = b''.join(row[i:i+colors]+solid for i in range(0, line, colors))
        rows.append(bytes(row))
    if color == 3: step, color = 4, 2
    elif color in (0, 2): step += wide
    left, top = (edge-w)//2, (edge-h)//2
    empty = b'\0'*(edge*step+1)
    body = empty*top+b''.join(b'\0'+bytes(left*step)+row+bytes((edge-w-left)*step) for row in rows)+empty*(edge-h-top)
    head = struct.pack('>IIBBBBB', edge, edge, depth, color | 4, 0, 0, 0)
    keep = [(kind, body_) for kind, body_ in chunks if kind in (b'iCCP', b'sRGB', b'gAMA', b'cHRM')]
    return SIGN+b''.join(struct.pack('>I', len(b))+k+b+struct.pack('>I', zlib.crc32(k+b))
                         for k, b in [(b'IHDR', head), *keep, (b'IDAT', zlib.compress(body, 9)), (b'IEND', b'')])


def into_program(exe, ico):
    """Put an .ico into a finished Windows program as its icon 1, which Blood's window shows in its title and on the
    taskbar. The program isn't built again: its resources move to a new section at the end, with the icon among them."""
    data = bytearray(exe.read_bytes())
    pe = struct.unpack_from('<I', data, 0x3c)[0] if data[:2] == b'MZ' and len(data) > 1024 else 0
    if not pe or data[pe:pe+4] != b'PE\0\0' or struct.unpack_from('<H', data, pe+24)[0] != 0x20b:
        raise SystemExit(f'{exe.name} is no 64-bit Windows program')
    count, = struct.unpack_from('<H', data, pe+6)
    table = pe+24+struct.unpack_from('<H', data, pe+20)[0]
    align, filing = struct.unpack_from('<II', data, pe+24+32)
    headers, = struct.unpack_from('<I', data, pe+24+60)
    sections = [struct.unpack_from('<IIII', data, table+40*i+8) for i in range(count)]
    signed = struct.unpack_from('<II', data, pe+24+112+8*4)
    where = pe+24+112+8*2
    at, _ = struct.unpack_from('<II', data, where)

    def place(address):
        for size, start, stored, offset in sections:
            if start <= address < start+max(size, stored):
                return offset+address-start
        raise SystemExit(f'{exe.name} has damaged resources')

    def name(key):
        if not key >> 31: return key
        start = place(at)+(key & 0x7fffffff)
        return bytes(data[start+2:start+2+2*struct.unpack_from('<H', data, start)[0]]).decode('utf-16le')

    def read(offset):
        start = place(at)+offset
        found = {}
        for i in range(sum(struct.unpack_from('<HH', data, start+12))):
            key, to = struct.unpack_from('<II', data, start+16+8*i)
            if to >> 31: found[name(key)] = read(to & 0x7fffffff)
            else:
                address, size, page, _ = struct.unpack_from('<IIII', data, place(at)+to)
                found[name(key)] = (bytes(data[place(address):place(address)+size]), page)
        return found

    tree = read(0) if at else {}
    if 14 in tree: return                   # it brings its own
    if signed[1]: raise SystemExit(f'{exe.name} is signed. Put its icon in before you sign it')
    image = ico.read_bytes()
    group = image[:6]
    pictures = tree.setdefault(3, {})
    for i in range(struct.unpack_from('<H', image, 4)[0]):
        w, h, colors, zero, planes, bits, size, offset = struct.unpack_from('<BBBBHHII', image, 6+16*i)
        pictures[i+1] = {1033: (image[offset:offset+size], 0)}
        group += struct.pack('<BBBBHHIH', w, h, colors, zero, planes or 1, bits or 32, size, i+1)
    tree[14] = {1: {1033: (group, 0)}}

    end = max(start+max(size, stored) for size, start, stored, _ in sections)
    base = (end+align-1)//align*align
    folders, words, leaves, bodies = [], [], [], []

    def order(keys): return sorted(keys, key=lambda k: (isinstance(k, int), k.upper() if isinstance(k, str) else k))

    # Windows wants all folders first, then the names, then where each thing is, then the things.
    def size_of(node): return 16+8*len(node)+sum(size_of(x) for x in node.values() if isinstance(x, dict))

    def strings(node):
        for key in order(node):
            if isinstance(key, str): yield key
            if isinstance(node[key], dict): yield from strings(node[key])

    def things(node):
        for key in order(node):
            if isinstance(node[key], dict): yield from things(node[key])
            else: yield node[key]

    position = size_of(tree)
    spelled = {}
    for word in strings(tree):
        if word not in spelled:
            spelled[word] = position
            words.append(struct.pack('<H', len(word.encode('utf-16le'))//2)+word.encode('utf-16le'))
            position += len(words[-1])
    gap = -position % 8
    first = position+gap
    position = first+16*sum(1 for _ in things(tree))
    for body, page in things(tree):
        position += -position % 8
        leaves.append(struct.pack('<IIII', base+position, len(body), page, 0))
        bodies.append((position, body))
        position += len(body)
    leaf = iter(range(first, first+16*len(leaves), 16))
    out = bytearray(position)

    def write(node, offset):
        """Put one folder at offset and what it holds behind it. Returns where the next one may go."""
        keys = order(node)
        names = sum(isinstance(k, str) for k in keys)
        struct.pack_into('<IIHHHH', out, offset, 0, 0, 0, 0, names, len(keys)-names)
        free = offset+16+8*len(keys)
        for i, key in enumerate(keys):
            inside = isinstance(node[key], dict)
            to = free | 1 << 31 if inside else next(leaf)
            if inside: free = write(node[key], free)
            struct.pack_into('<II', out, offset+16+8*i, spelled[key] | 1 << 31 if isinstance(key, str) else key, to)
        return free

    write(tree, 0)
    middle = b''.join(words)+bytes(gap)+b''.join(leaves)
    out[first-gap-sum(map(len, words)):first+16*len(leaves)] = middle
    for offset, body in bodies: out[offset:offset+len(body)] = body
    if table+40*(count+1) > headers: raise SystemExit(f'{exe.name} has no room for one more section')
    data += bytes(-len(data) % filing)
    stored = (len(out)+filing-1)//filing*filing
    for i, section in enumerate(sections):
        if section[1] == at: struct.pack_into('8s', data, table+40*i, b'.rsrc0')
    struct.pack_into('<8sIIIIIIHHI', data, table+40*count, b'.rsrc', len(out), base, stored, len(data), 0, 0, 0, 0, 0x40000040)
    struct.pack_into('<H', data, pe+6, count+1)
    struct.pack_into('<I', data, pe+24+8, struct.unpack_from('<I', data, pe+24+8)[0]+stored)
    struct.pack_into('<I', data, pe+24+56, (base+len(out)+align-1)//align*align)
    struct.pack_into('<I', data, pe+24+64, 0)
    struct.pack_into('<II', data, where, base, len(out))
    exe.write_bytes(data+out+bytes(stored-len(out)))
