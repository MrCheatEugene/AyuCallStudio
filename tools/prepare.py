import re
import xml.etree.ElementTree as ET
from pathlib import Path

project = Path(__file__).resolve().parents[1]
checkout = project.parent / 'tdesktop'
out = checkout / 'out/Telegram/Telegram.vcxproj'
ns = '{http://schemas.microsoft.com/developer/msbuild/2003}'
groups = ET.parse(out).getroot().findall(ns + 'ItemDefinitionGroup')
group = next(node for node in groups if 'MinSizeRel' in node.attrib.get('Condition', ''))
cl = group.find(ns + 'ClCompile')
raw = cl.find(ns + 'AdditionalIncludeDirectories').text
inc = [Path(path) for path in raw.split(';') if path and not path.startswith('%(')]
options = cl.find(ns + 'AdditionalOptions').text
inc.extend(Path(path) for path in re.findall(r'/external:I "([^"]+)"', options))

sdk = project / 'sdk/SourceFiles'
generated = set()


def make_header(relative, content):
    target = sdk / relative
    generated.add(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.is_file() or target.read_bytes() != content:
        target.write_bytes(content)


# Keep the plugin entry points exported and omit host-only export annotations.
source = checkout / 'Telegram/SourceFiles'
for path in source.rglob('*.h'):
    raw = path.read_bytes()
    if path.name in ('AyuPlugin.h', 'AyuPlugin.QT.h', 'stdafx.h'):
        make_header(path.relative_to(source), raw)
    elif b'__declspec(dllexport)' in raw:
        make_header(path.relative_to(source), raw.replace(b'__declspec(dllexport)', b''))

# MSVC rejects dllimport on the out-of-line definition of this template.
wrap = Path('ui/wrap/wrap.h')
raw = (checkout / 'Telegram/lib_ui' / wrap).read_bytes()
make_header(wrap, raw.replace(b'PLE_UI_EXPORT Wrap<', b'Wrap<'))
for stale in set(sdk.rglob('*.h')) - generated:
    stale.unlink()

libs = group.find(ns + 'Link').find(ns + 'AdditionalDependencies').text.split(';')
qt_libs = [Path(lib) for lib in libs if Path(lib).name in {
    'Qt6Core.lib', 'Qt6Gui.lib', 'Qt6BundledPcre2.lib', 'Qt6BundledLibpng.lib',
    'Qt6BundledHarfbuzz.lib', 'libzs.lib', 'liblcms2.a',
}]
host = out.parent / 'MinSizeRel/AyuGram.lib'
if not host.is_file():
    raise SystemExit(f'Missing AyuGram import library: {host}')


def cmake_list(name, paths):
    entries = [f'    "{path.as_posix()}"' for path in dict.fromkeys(paths)]
    return '\n'.join([f'set({name}', *entries, ')\n'])


data = cmake_list('HOST_INCLUDES', [sdk, *inc]) + cmake_list('HOST_LIBS', [host, *qt_libs])
config = project / 'HostIncludes.cmake'
if not config.is_file() or config.read_text(encoding='utf-8') != data:
    config.write_text(data, encoding='utf-8', newline='\r\n')
