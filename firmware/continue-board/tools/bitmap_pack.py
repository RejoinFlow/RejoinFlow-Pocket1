"""Encode firmware bitmaps as literal spans and repeated bytes."""


def pack_bits(pixels):
    packed = bytearray()
    pos = 0
    while pos < len(pixels):
        run = 1
        while run < 128 and pos + run < len(pixels) and pixels[pos + run] == pixels[pos]:
            run += 1
        if run >= 3:
            packed.extend((0x80 | (run - 1), pixels[pos]))
            pos += run
            continue
        start = pos
        pos += run
        while pos < len(pixels) and pos - start < 128:
            if pos + 2 < len(pixels) and pixels[pos] == pixels[pos + 1] == pixels[pos + 2]:
                break
            pos += 1
        packed.append(pos - start - 1)
        packed.extend(pixels[start:pos])
    return packed
