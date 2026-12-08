"""Build a private Chloe asset from page-relative Lost Legacy resources."""
from bisect import bisect_right
from pathlib import Path
import struct

from pak_material import Pak


def align(value, boundary=16):
    return (value + boundary - 1) // boundary * boundary


class Builder:
    """Keep original page indices and original relative offsets stable.

    Locations used by callers are (page, offset). New pages hold arrays and
    streams. The page table and pointer list are rebuilt at serialization.
    """

    def __init__(self, source):
        self.source = Pak(source)
        p = self.source
        self.header = bytearray(p.data[:44])
        count, table, banks, fixups = p.unpack("<4I", 16)
        if (table, banks, fixups) != (44, 8, 44 + count * 12):
            raise ValueError("Unsupported retail PAK header")
        for bank in range(1, banks):
            if any(p.unpack("<3I", fixups + bank * 12)):
                raise ValueError("Unsupported relocation bank")
        self.starts = [s for s, _ in p.pages]
        self.pages = [bytearray(p.data[s:s+size]) for s, size in p.pages]
        self.owners = [p.unpack("<I", table+i*12+8)[0] for i in range(count)]
        self.links = {self.location(key): target for key, target in p.links.items()}
        last, size = p.pages[-1]
        self.raw = bytearray(p.data[last+size:])
        if len(self.raw) != p.unpack("<I", 32)[0]:
            raise ValueError("Unexpected texture data tail")
        self.current = {}
        self.stream_owner = self.owners[-1]

    def location(self, absolute):
        page = bisect_right(self.starts, absolute) - 1
        if page < 0 or absolute >= sum(self.source.pages[page]):
            raise ValueError("Address outside original pages")
        return page, absolute - self.starts[page]

    def new_page(self, owner, resources=0):
        index = len(self.pages)
        self.pages.append(bytearray(struct.pack("<QIIHH", 0xDEADBEEFDEADBEEF, 0, 0, owner, resources)) + bytearray(16 * resources))
        self.owners.append(owner)
        return index

    def append(self, data, page=None, alignment=16, owner=0):
        if page is None:
            page = self.current.get(owner)
            if page is None or align(len(self.pages[page]), alignment) + len(data) > 1048512:
                page = self.new_page(owner)
                self.current[owner] = page
        content = self.pages[page]
        start = align(len(content), alignment)
        if start + len(data) > 1048512:
            raise ValueError("A resource exceeds the retail page size")
        content.extend(bytes(start-len(content)))
        content.extend(data)
        return page, start

    def write(self, address, offset, fmt, *values):
        page, at = address
        struct.pack_into(fmt, self.pages[page], at+offset, *values)

    def link(self, address, offset, target):
        page, at = address
        self.links[page, at+offset] = target[0]
        self.write(address, offset, "<Q", target[1])

    def clone(self, original, size, page=None):
        p = self.source
        dest = self.append(p.data[original:original+size], page)
        self.copy_links(original, size, dest)
        return dest

    def copy_links(self, original, size, dest):
        for at, target in self.source.links.items():
            if original <= at < original+size:
                self.links[dest[0], dest[1]+at-original] = target

    def move_references(self, original, size, dest):
        source_page, begin = self.location(original)
        for address, target in list(self.links.items()):
            if target == source_page:
                offset, = struct.unpack_from("<Q", self.pages[address[0]],address[1])
                if begin <= offset < begin+size:
                    self.link(address,0,(dest[0],dest[1]+offset-begin))

    def extend_array(self, original, size, added):
        page, start = self.location(original)
        dest = self.append(self.pages[page][start:start+size]+bytes(added))
        for (owner, offset), target in list(self.links.items()):
            if owner == page and start <= offset < start+size:
                self.links[dest[0],dest[1]+offset-start] = target
        self.move_references(original,size,dest)
        return dest

    def save(self, path):
        fixups = 44 + 12*len(self.pages)
        relocations = align(fixups + 96)
        header_size = relocations + 8*len(self.links)
        head = bytearray(align(header_size))
        head[:44] = self.header
        struct.pack_into("<I", head, 4, header_size)
        struct.pack_into("<I", head, 16, len(self.pages))
        struct.pack_into("<II", head, 28, fixups, len(self.raw))
        struct.pack_into("<3I", head, fixups, 0, relocations, len(self.links))
        for i, ((page, offset), target) in enumerate(self.links.items()):
            value, = struct.unpack_from("<Q", self.pages[page], offset)
            if value >= len(self.pages[target]):
                raise ValueError(f"Out-of-range relocation {page}/{offset} to {target}/{value}")
            struct.pack_into("<HHI", head, relocations+i*8, page, target, offset)
        position = len(head)
        for i, content in enumerate(self.pages):
            content.extend(bytes(align(len(content))-len(content)))
            struct.pack_into("<I", content, 12, len(content))
            struct.pack_into("<3I", head, 44+i*12, position, len(content), self.owners[i])
            position += len(content)
        path = Path(path)
        with path.open("wb") as stream:
            stream.write(head)
            for content in self.pages:
                stream.write(content)
            stream.write(self.raw)
