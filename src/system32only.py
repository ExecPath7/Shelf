# Runs after linking. Switches on "load DLLs from System32 only" (LoadConfig in main.cpp) for linkers that leave the entry empty.
# Usage: python system32only.py Program.exe
import struct, sys

path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
pe = struct.unpack_from('<I', data, 60)[0]
assert data[pe:pe + 4] == b'PE\0\0' and struct.unpack_from('<H', data, pe + 24)[0] == 0x20B, 'not a 64-bit program'
entry = pe + 24 + 112 + 10 * 8                      # data directory 10: load configuration
if struct.unpack_from('<I', data, entry)[0]:
    sys.exit(0)                                     # the linker did it
table = struct.pack('<I', 148) + bytes(74) + struct.pack('<H', 0x800) + bytes(68)
sections = pe + 24 + struct.unpack_from('<H', data, pe + 20)[0]
found = []
for i in range(struct.unpack_from('<H', data, pe + 6)[0]):
    at = sections + i * 40
    size, rva, raw, start = struct.unpack_from('<IIII', data, at + 8)
    if data[at:at + 8].rstrip(b'\0') != b'.rdata':
        continue
    k = data.find(table, start, start + raw)
    while k >= 0:
        found.append(rva + k - start)
        k = data.find(table, k + 1, start + raw)
assert len(found) == 1, 'expected the table once, found it %d times' % len(found)
struct.pack_into('<II', data, entry, found[0], 148)
check = pe + 24 + 64                                # the checksum has to match again
struct.pack_into('<I', data, check, 0)
total = 0
for (word,) in struct.iter_unpack('<H', bytes(data) + b'\0' * (len(data) % 2)):
    total += word
while total >> 16:
    total = (total & 0xFFFF) + (total >> 16)
struct.pack_into('<I', data, check, total + len(data))
open(path, 'wb').write(data)
print('System32 only: on')
