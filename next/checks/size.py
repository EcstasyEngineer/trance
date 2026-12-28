"""What a program is made of: size.py trance.exe [groups]

Reads the linker's map beside the program. Sizes are the distance to the next symbol, so they include padding; what the
file has beyond the symbols (headers, relocations, unwind data) is the last line. Groups are libraries and object files.
"""
import collections, os, re, struct, sys

program = sys.argv[1]
most = int(sys.argv[2]) if len(sys.argv) > 2 else 25
data = open(program, 'rb').read()
pe = struct.unpack_from('<I', data, 60)[0]
count, optional = struct.unpack_from('<H', data, pe + 6)[0], struct.unpack_from('<H', data, pe + 20)[0]
sections = []
for i in range(count):
    name, virtual, rva, raw, at = struct.unpack_from('<8sIIII', data, pe + 24 + optional + i * 40)
    sections.append((name.rstrip(b'\0').decode(), virtual, rva, raw, at))


def offset(rva):
    return next(at + rva - start for _, size, start, raw, at in sections if start <= rva < start + max(size, raw))


def text(at):
    return data[at:data.index(b'\0', at)].decode()


def imports(directory, step, name_at):
    rva = struct.unpack_from('<I', data, pe + 24 + 112 + directory * 8)[0]
    if not rva: return []
    at, out = offset(rva), []
    while struct.unpack_from('<I', data, at + name_at)[0]:
        out.append(text(offset(struct.unpack_from('<I', data, at + name_at)[0])))
        at += step
    return out


print(f'{os.path.basename(program)}: {len(data)} bytes')
print('  sections  ' + ', '.join(f'{name} {raw}' for name, _, _, raw, _ in sections))
print('  imports   ' + ', '.join(imports(1, 20, 12)))
delayed = imports(13, 32, 4)
if delayed: print('  delayed   ' + ', '.join(delayed))
symbols = set()
for line in open(os.path.splitext(program)[0] + '.map', encoding='utf8', errors='replace'):
    m = re.match(r'\s*([0-9a-f]{4}):[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s+(?:[fi] )*\s*(\S.*)$', line)
    if m and m[1] != '0000': symbols.add((int(m[3], 16), m[4].strip(), m[2]))
base = struct.unpack_from('<Q', data, pe + 24 + 24)[0]
symbols = sorted(symbols)
groups, total = collections.Counter(), 0
for i, (address, group, _) in enumerate(symbols):
    rva = address - base
    section = next(((start, size, raw) for _, size, start, raw, _ in sections if start <= rva < start + size), None)
    if not section: continue
    # What is not in the file, such as zeroed memory, costs nothing here.
    end = min(section[0] + min(section[1], section[2]), symbols[i + 1][0] - base if i + 1 < len(symbols) else 1 << 60)
    size = max(end - rva, 0)
    total += size
    library, _, part = group.partition(':')
    groups[library if part else group] += size
for group, size in groups.most_common(most): print(f'  {size:9}  {group}')
print(f'  {len(data) - total:9}  (headers, padding, unwind data and relocations)')
