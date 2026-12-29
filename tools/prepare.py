
import re
import struct
import xml.etree.ElementTree as ET
from pathlib import Path

project = Path(__file__).resolve().parents[1]
checkout = project.parent / 'tdesktop'
out = checkout / 'out/Telegram/Telegram.vcxproj'
ns = '{http://schemas.microsoft.com/developer/msbuild/2003}'
tree = ET.parse(out)
cl = next(node for node in tree.getroot().findall(ns+'ItemDefinitionGroup')
          if 'MinSizeRel' in node.attrib.get('Condition','')).find(ns+'ClCompile')
raw = cl.find(ns+'AdditionalIncludeDirectories').text
inc = [Path(path) for path in raw.split(';') if path and not path.startswith('%(')]
inc += [Path(path) for path in re.findall(r'/external:I "([^"]+)"',
       cl.find(ns+'AdditionalOptions').text)]
inc = list(dict.fromkeys(inc))
sdk = project / 'sdk'
for name in ['SourceFiles','lib_ui','lib_base','lib_webrtc']:
    source = checkout / 'Telegram' / name
    for p in source.rglob('*.h'):
        raw = p.read_bytes()
        if b'__declspec(dllexport)' not in raw:
            continue
        target = sdk / p.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        adjusted = raw.replace(b'__declspec(dllexport)', b'')
        if not target.is_file() or target.read_bytes() != adjusted:
            target.write_bytes(adjusted)
data = ['set(HOST_INCLUDES', '    "' + sdk.as_posix() + '"']
data += ['    "'+p.as_posix()+'"' for p in inc] + [')']
(project/'HostIncludes.cmake').write_text('\n'.join(data)+'\n',encoding='utf-8',newline='\r\n')

image = (checkout/'out/MinSizeRel/AyuGram.exe').read_bytes()
pe = struct.unpack_from('<I', image, 0x3c)[0]
_, count, timestamp = struct.unpack_from('<HHI', image, pe+4)
optional_size = struct.unpack_from('<H', image, pe+20)[0]
optional = pe+24
image_size = struct.unpack_from('<I', image, optional+56)[0]
if timestamp != 0x6B1EE92F or image_size != 0xEF9A000:
    raise SystemExit('AyuGram build changed. Verify the callback and offsets before binding.')
sections = []
for i in range(count):
    sections.append(struct.unpack_from('<IIII', image, optional+optional_size+i*40+8))
def offset(rva):
    return next(raw+rva-start for virtual,start,size,raw in sections
                if start <= rva < start+min(virtual,size))
def word(rva):
    return struct.unpack_from('<I',image,offset(rva))[0]
def string(rva):
    start=offset(rva)
    return image[start:image.index(b'\0',start)].decode('ascii')
def call(rva):
    p=offset(rva)
    assert image[p] == 0xe8
    return rva+5+struct.unpack_from('<i',image,p+1)[0]
table=offset(struct.unpack_from('<I',image,optional+112)[0])
n,functions,names,ords=struct.unpack_from('<IIII',image,table+24)
exports={string(word(names+4*i)):word(functions+4*struct.unpack_from('<H',image,offset(ords+2*i))[0])
         for i in range(n)}
destructor=call(exports['??1LabelSimple@Ui@@UEAA@XZ']+0xd)
free=call(destructor+0x72)
start=offset(free)
sig=', '.join(hex(v) for v in image[start:start+16])
header='#pragma once\n#include <array>\n#include <cstdint>\nnamespace HostBuild {\n'
header+=f'inline constexpr uintptr_t DeallocateRva = {free:#x};\n'
header+=f'inline constexpr auto DeallocateBytes = std::array<unsigned char, 16>{{ {sig} }};\n'
header+='}\n'
(project/'src/HostQt.h').write_text(header,encoding='utf-8',newline='\r\n')
print(f'Host Qt deallocator RVA {free:#x}')
