"""Build the real import pipeline on the Windows host, then boot it with cards."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import zipfile
import zlib

tests = Path(__file__).resolve().parent
fw = tests.parent
repo = fw.parents[1]
idf = Path(os.environ.get("IDF_PATH", "D:/esp-idf/.espressif/v5.5.4/esp-idf"))
gcc = shutil.which("gcc") or "C:/msys64/ucrt64/bin/gcc.exe"
digest = lambda data: hashlib.sha256(data).hexdigest()

args_parser = argparse.ArgumentParser()
args_parser.add_argument("--sharp-font", type=Path)
args_parser.add_argument("--large-font", type=Path)
args_parser.add_argument("--sharp-preview", type=Path)
args_parser.add_argument("--typography-preview", type=Path)
args = args_parser.parse_args()

def grayscale_png(frame):
    # Canonical 528x792 CTF2 payload. Mono white pixels are set bits.
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    data = b"".join(b"\0" + frame[y*66:(y+1)*66] for y in range(792))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB",528,792,1,0,0,0,0)) +
            chunk(b"IDAT", zlib.compress(data,9)) + chunk(b"IEND", b""))

def placements(text, pixels, pitch=32, imported=False):
    # Independently verify all glyph placements from the exact saved sidecar.
    close = "\u2019\u201d\u2026\u3001\u3002\u3009\u300b\u300d\u300f\u3011\u3015\uff01\uff05\uff09\uff0c\uff0e\uff1a\uff1b\uff1f\uff3d\uff5d"
    left,right,hang,top = (16,508,520,104) if pixels==28 and not imported else (32,496,512,124)
    x,y,orphans,steps = left,top,0,0
    cells=[]
    for c in text:
        if c == "\r":
            continue
        if c == "\n":
            x,y = left,y+pitch
            continue
        advance = 32 if c == "\t" else 16 if ord(c)<128 else (pixels or 24)
        edge = 496 if 32<ord(c)<127 else right
        if x+advance>edge and not(pixels and not imported and c in close and x<=edge and x+advance<=hang):
            x,y = left,y+pitch
        if x == left and c in close:
            orphans += 1
        if ord(c)>=127 and c not in "\u3000\ufeff":
            cells.append((ord(c),x,y))
        x += advance
        steps = (y-top)//pitch
    return orphans,cells,steps

def check_native_frame(frame, atlas, pixels, placements, reinforce=True, source_pixels=None):
    source_pixels = source_pixels or pixels
    stride=(source_pixels+7)//8
    size=source_pixels*stride
    for cp,x,y in placements:
        glyph=atlas[8+size*cp:8+size*(cp+1)]
        assert any(glyph)
        strengthen=reinforce and pixels==28 and (0x3400<=cp<=0x4dbf or 0x4e00<=cp<=0x9fff or 0xf900<=cp<=0xfaff)
        for dy in range(pixels):
            sy=dy*source_pixels//pixels
            row=int.from_bytes(glyph[sy*stride:(sy+1)*stride], "big")
            # Add the preceding stroke's pixel only when both following
            # source pixels are white. Mask unused row bits and the last cell.
            if strengthen:
                addable=((1<<(stride*8))-1)&~((1<<(stride*8-pixels+1))-1)
                row|=(row>>1)&~(row|(row<<1))&addable
            for dx in range(pixels):
                sx=dx*source_pixels//pixels
                expected=bool(row&(1<<(stride*8-1-sx)))
                shown=not(frame[(y+dy)*66+(x+dx)//8] & (128>>(x+dx)%8))
                assert shown==expected

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    reader = root / "import.exe"
    includes = [tests/"raw-import-stubs",tests/"stubs",tests/"media-stubs",fw/"main",
                repo/"firmware/hardware-test/main",idf/"components/json/cJSON"]
    compile_args=[gcc,"-std=c17","-Wall","-Wextra","-Werror",*[f"-I{i}" for i in includes]]
    if args.sharp_font:
        compile_args.extend(["-DCB_BOARD_V3_NON_TOUCH=1","-DCB_TEST_LOCKS","-DCB_TEST_RAW_CAPS"])
    # Scope the allocation ceiling to the real raw importer. The test itself
    # and unrelated libraries still use their normal host allocator.
    importer=root/"raw_books.o"
    io_hooks = ["-Dfseek=raw_book_test_fseek","-Dfread=raw_book_test_fread","-DvTaskDelay=raw_book_test_delay",
                "-Dfree=raw_book_test_free",
                "-Dmbedtls_sha256_update=raw_book_test_sha256_update"] if args.sharp_font else []
    subprocess.run([*compile_args,"-Dmalloc=raw_book_test_malloc","-Dcalloc=raw_book_test_calloc",
                    *io_hooks,"-c",fw/"main/raw_books.c","-o",importer],check=True)
    sources = [tests/"raw-book-import-test.c",importer,fw/"main/raw_epub.c",
               tests/"tinfl-host.c",tests/"host_runtime.c",fw/"main/policy.c",fw/"main/reading_context.c",idf/"components/json/cJSON/cJSON.c"]
    if args.sharp_font:
        sources.extend([fw/"main/reader_system_font.c",fw/"main/book_decoder.c"])
    subprocess.run([*compile_args,*sources,"-lz","-lbcrypt","-lcrypt32","-o",reader],check=True)
    for drive in ["tf","internal"]:
        for folder in ["tmp","books","Inbox"]:
            (root/drive/folder).mkdir(parents=True)
    font = fw/"assets/reader-font.bin"
    card_font = root/"tf/reader-font.bin"
    shutil.copyfile(font,card_font)
    def boot(**env):
        return subprocess.check_output([reader],cwd=root,text=True,env=os.environ|env)
    assert "internal_ready" in boot()
    assert digest((root/"internal/reader-font.bin").read_bytes()) == digest(font.read_bytes())
    card_font.unlink()  # A second card has source files only.
    source=(root/"tf/Inbox/novel.txt")
    source.write_text("《测试书名》\n私用字：\ue011\n"+"第一章\n图书和笔记。\n" * 1800,encoding="utf-8")
    epub=root/"tf/Inbox/story.epub"
    with zipfile.ZipFile(epub,"w",compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr("META-INF/container.xml",'<container><rootfiles><rootfile full-path="OEBPS/book.opf"/></rootfiles></container>')
        z.writestr("OEBPS/book.opf",
                   '<package><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
                   '<!-- <dc:creator>Hidden Name</dc:creator> -->'
                   '<dc:creator id="translation">Book Translator</dc:creator>'
                   '<meta refines="#translation" property="role">trl</meta>'
                   '<dc:creator id="author">Exact &amp; Verified</dc:creator>'
                   '<meta refines="#author" property="role">aut</meta></metadata>'
                   '<manifest><item id="b" href="b.xhtml" media-type="application/xhtml+xml"/>'
                   '<item id="a" href="a.xhtml" media-type="application/xhtml+xml"/></manifest>'
                   '<spine><itemref idref="a"/><itemref idref="b"/></spine></package>')
        for page in ["a","b"]:
            z.writestr(f"OEBPS/{page}.xhtml",f"<html><head><title>Ignored</title></head><body><p>{page} &amp; 文字 </p></body></html>")
    library=root/"tf/books"
    assert "Book import incomplete" in boot(CB_TEST_CORRUPT_SPOOL="1")
    assert not list(library.iterdir()) and not list((root/"tf/tmp").glob("ri*"))
    assert "TF books imported" in boot(CB_TEST_LOW_PUBLISH_SPACE="1",CB_TEST_EXPECT_FRESH_MARKER_READBACK="1")
    markers=list(library.glob("*.book"))
    assert len(markers)==2, list(library.iterdir())
    for marker in markers:
        contents=marker.read_bytes()
        assert contents[:64].decode()==digest(contents[64:])
        wrapper=json.loads(contents[64:]);edition=wrapper["manifest"]
        if wrapper["inboxName"]=="novel.txt":
            assert edition["title"]=="测试书名"
            assert "author" not in edition
            assert source.stat().st_size>32768 and len(edition["pages"])>64
        else:
            assert edition["author"]=="Exact & Verified"
        src=(root/"tf/Inbox"/wrapper["inboxName"]).read_bytes()
        assert edition["sourceRevision"]==digest(src)
        excerpts=[]
        for spec in edition["pages"]:
            payload=(library/(spec["sha256"]+".ctz")).read_bytes()
            assert digest(payload)==spec["sha256"]
            data=zlib.decompress(payload)
            assert data.startswith(b"CTF2\x01\0\0\0") and len(data)==52280
            if spec["kind"]!="text":continue
            raw=(library/(spec["text"]["sha256"]+".txt")).read_bytes()
            assert digest(raw)==spec["text"]["sha256"]
            side=json.loads(raw)
            assert len(side["excerpt"])==side["endOffset"]-side["startOffset"]
            excerpts.append(side["excerpt"])
        if wrapper["inboxName"]=="novel.txt":
            assert "".join(excerpts)==src.decode("utf-8")
        else:
            assert excerpts==["a & 文字","b & 文字"]
    before={f.name:digest(f.read_bytes()) for f in library.iterdir()}
    if args.sharp_font:
        shutil.copyfile(font,card_font)
        boot(CB_TEST_EXPECT_EXISTING_MARKER_CHUNKS="1",CB_TEST_EXPECT_LEGACY_DEFERRED="1")
        epub_marker=next(p for p in markers if b'"inboxName":"story.epub"' in p.read_bytes())
        original_marker=epub_marker.read_bytes()
        old_wrapper=json.loads(original_marker[64:])
        del old_wrapper["manifest"]["author"]
        old_payload=json.dumps(old_wrapper,ensure_ascii=False,separators=(",",":")).encode("utf-8")
        old_marker=digest(old_payload).encode("ascii")+old_payload
        epub_marker.write_bytes(old_marker)
        boot(CB_TEST_EXPECT_LEGACY_AUTHOR="1")
        assert epub_marker.read_bytes()==old_marker
        epub_marker.write_bytes(original_marker)
        card_font.unlink()
        assert "Book import incomplete" in boot(CB_TEST_DRIFT_MARKER_PREFIX="1")
        assert before=={f.name:digest(f.read_bytes()) for f in library.iterdir()}
    with zipfile.ZipFile(root/"tf/Inbox/protected.epub","w") as zipout:
        zipout.writestr("META-INF/encryption.xml","<encrypted/>")
    (root/"tf/Inbox/truncated.txt").write_bytes(b"chapter one\n"*1100 + b"\xff")
    boot()
    assert {f.name:digest(f.read_bytes()) for f in library.iterdir()}==before
    assert not list((root/"tf/tmp").glob("ri-*"))
    for index in range(9):
        (root/f"tf/Inbox/a-empty-{index}.txt").touch()
    (root/"tf/Inbox/z_later.TXT").write_bytes(b"\xef\xbb\xbfChapter one\nA new book in a later batch.\n")
    assert "Book file empty or missing" in boot()
    assert any(b"z_later.TXT" in active.read_bytes() for active in library.glob("*.book"))
    assert all(digest((library/name).read_bytes()) == prior for name, prior in before.items())
    marker=next(p for p in markers if b"novel.txt" in p.read_bytes())
    subprocess.run([reader,"raw",marker],cwd=root,check=True)
    source.unlink()
    subprocess.run([reader,"legacy",marker],cwd=root,check=True)
    # Use the exact starter files shipped with USB transfer. A verified font
    # followed by a glyph read failure must leave no installed edition.
    kit=root/"usb-starter"
    for drive in ["tf","internal"]:
        for folder in ["tmp","books","Inbox"]:
            (kit/drive/folder).mkdir(parents=True)
    shutil.copyfile(font,kit/"tf/reader-font.bin")
    shipped=sorted((fw/"assets/tf-sample-books/Continue/Inbox").iterdir())
    for book in shipped:
        shutil.copyfile(book,kit/"tf/Inbox"/book.name)
    errors=subprocess.check_output([reader],cwd=kit,text=True,env=os.environ|{"CB_TEST_FAIL_GLYPH_READS":"1"})
    assert "internal_ready" in errors and "Reader font glyph read failed" in errors, errors
    assert not list((kit/"tf/books").glob("*.book"))
    installed=subprocess.check_output([reader],cwd=kit,text=True)
    assert "internal_ready" in installed and "TF books imported" in installed, installed
    markers=[json.loads(marker.read_bytes()[64:]) for marker in (kit/"tf/books").glob("*.book")]
    assert {marker["inboxName"] for marker in markers}=={book.name for book in shipped}
    assert len(markers)==3 and all(len(marker["manifest"]["pages"])>1 for marker in markers)
    if args.sharp_font:
        marker=next(p for p in (kit/"tf/books").glob("*.book") if b"ferry-lamp.txt" in p.read_bytes())
        edition=json.loads(marker.read_bytes()[64:])["manifest"]
        originals={p.name:digest(p.read_bytes()) for p in (kit/"tf/books").iterdir()}
        subprocess.run([reader,"font-fallback",marker],cwd=kit,check=True)
        sharp=kit/"tf/reader-font-24.bin"
        atlas=args.sharp_font.read_bytes()
        assert len(atlas)==4718600 and atlas.startswith(b"CBFONT2\0")
        # A blank TF card contains only source files. The exact shipped system
        # pack supplies new page bitmaps and existing-page redraws from internal storage.
        system=root/"system-reader"
        for drive in ["tf","internal"]:
            for folder in ["tmp","books","Inbox"]:
                (system/drive/folder).mkdir(parents=True)
        bundled=repo/"web/public/reader-system-28.bin"
        internal_font=system/"internal/books/system-reader-28.bin"
        shutil.copyfile(bundled,internal_font)
        with zipfile.ZipFile(repo/"web/public/reader-font.zip") as archive:
            system_atlas=archive.read("reader-font-28.bin")
        system_body="清晰的阅读文字。\n直接导入中文。\n"
        source=(system/"tf/Inbox/system.txt")
        source.write_bytes(system_body.encode("utf-8"))
        new_books=system/"tf/books"
        shutil.copyfile(kit/"tf/Inbox/ferry-lamp.txt",system/"tf/Inbox/ferry-lamp.txt")
        for old in (kit/"tf/books").iterdir():
            shutil.copyfile(old,new_books/old.name)
        result=subprocess.check_output([reader],cwd=system,text=True,env=os.environ|{"CB_TEST_SYSTEM_READER":"1"})
        assert "internal_ready" in result and "TF books imported" in result
        assert not list((system/"tf").glob("reader-font*.bin"))
        assert all(digest((new_books/name).read_bytes())==value for name,value in originals.items())
        new_marker=next(p for p in new_books.glob("*.book") if b'"inboxName":"system.txt"' in p.read_bytes())
        new_edition=json.loads(new_marker.read_bytes()[64:])["manifest"]
        source_digest=digest(source.read_bytes())
        assert new_edition["version"]==digest(f"local-reader-2-{source_digest}".encode("ascii"))
        spec=new_edition["pages"][0]
        actual=zlib.decompress((new_books/(spec["sha256"]+".ctz")).read_bytes())[8:]
        check_native_frame(actual,system_atlas,28,placements(system_body,28,imported=True)[1],reinforce=False)
        check_native_frame((system/"system-render.raw").read_bytes(),system_atlas,28,placements(system_body,28,36)[1])
        dense=("清"*18+"\n")*17
        check_native_frame((system/"system-dense.raw").read_bytes(),system_atlas,24,
                           placements(dense,24)[1],source_pixels=28)
        sidecar=json.loads((new_books/(spec["text"]["sha256"]+".txt")).read_bytes())
        assert sidecar["excerpt"]==system_body and sidecar["startOffset"]==0 and sidecar["endOffset"]==len(system_body)
        saved={p.name:digest(p.read_bytes()) for p in new_books.iterdir()}
        internal_font.unlink()
        subprocess.run([reader],cwd=system,check=True)
        assert saved=={p.name:digest(p.read_bytes()) for p in new_books.iterdir()}
        print("V3 system font: blank TF import has an exact native raster, existing editions retain hashes, internal font redraws with TF absent")
        sharp.write_bytes(b"x"+atlas[1:])
        subprocess.run([reader,"font-fallback",marker],cwd=kit,check=True)
        sharp.write_bytes(atlas)
        large_path=kit/"tf/reader-font-28.bin"
        if args.large_font:
            large_atlas=args.large_font.read_bytes()
            assert len(large_atlas)==7340040 and large_atlas.startswith(b"CBFONT3\0")
            large_path.write_bytes(b"x"+large_atlas[1:])
            provision=root/"native-and-compat"
            for drive in ["tf","internal"]:
                for folder in ["tmp","books","Inbox"]:
                    (provision/drive/folder).mkdir(parents=True)
            (provision/"tf/reader-font-24.bin").write_bytes(atlas)
            (provision/"tf/reader-font-28.bin").write_bytes(large_atlas)
            shutil.copyfile(font,provision/"tf/reader-font.bin")
            subprocess.run([reader],cwd=provision,check=True,env=os.environ|{
                "CB_TEST_EXPECT_FONT_STREAMS":"1","CB_TEST_EXPECT_FONT_ONLY_PROVISION":"1"})
            assert (provision/"internal/reader-font.bin").read_bytes()==font.read_bytes()
        subprocess.run([reader,"sharp",marker],cwd=kit,check=True)
        if args.large_font:
            large_path.write_bytes(large_atlas)
            subprocess.run([reader],cwd=kit,env=os.environ|{"CB_TEST_EXPECT_FONT_STREAMS":"1"},check=True)
            subprocess.run([reader],cwd=kit,env=os.environ|{
                "CB_TEST_EXPECT_FONT_STREAMS":"1","CB_TEST_SMALL_FONT_DMA":"1"},check=True)
            subprocess.run([reader],cwd=kit,env=os.environ|{
                "CB_TEST_EXPECT_FONT_STREAMS":"1","CB_TEST_LIMITED_FONT_DMA":"1"},check=True)
            subprocess.run([reader],cwd=kit,env=os.environ|{
                "CB_TEST_EXPECT_FONT_STREAMS":"1","CB_TEST_FAIL_FONT_DMA":"1"},check=True)
            subprocess.run([reader],cwd=kit,env=os.environ|{"CB_TEST_REMOVE_AT_FONT_COMPLETION":"1"},check=True)
            large_path.write_bytes(large_atlas+b"\0")
            subprocess.run([reader],cwd=kit,env=os.environ|{"CB_TEST_OVERSIZED_FONT_AFTER_STAT":"1"},check=True)
            large_path.write_bytes(large_atlas)
            sharp.unlink()
            subprocess.run([reader,"large-only",marker],cwd=kit,check=True)
            sharp.write_bytes(atlas)
            subprocess.run([reader,"large",marker],cwd=kit,check=True)
            if args.typography_preview:
                sample=(fw/"assets/tf-sample-books/Continue/Inbox/field-notebook.txt").read_text(encoding="utf-8-sig")
                paragraphs=sample.split("\n\n")
                first=next(p for p in paragraphs if p.startswith("\u627e\u4e00\u6761\u5e38\u8d70\u7684\u8def"))
                second=next(p for p in paragraphs if p.startswith("\u7eb8\u4e0a\u4e0d\u7528\u753b\u51c6\u8ddd\u79bb"))
                end="\u5c31\u4fdd\u6301\u4e24\u6761\u7ebf\u3002"
                assert end in second
                excerpt=first+"\n\n"+second[:second.index(end)+len(end)]
                fixture=kit/"typography-sample.txt"
                fixture.write_bytes(excerpt.encode("utf-8"))
                subprocess.run([reader,"typography",fixture],cwd=kit,check=True)
                args.typography_preview.mkdir(parents=True,exist_ok=True)
                proof={"excerptSha256":digest(excerpt.encode("utf-8"))}
                for code in (34,379):
                    stem=f"typography-{code}"
                    raster=(kit/(stem+".raw")).read_bytes()
                    (args.typography_preview/(stem+".raw")).write_bytes(raster)
                    (args.typography_preview/(stem+".png")).write_bytes(grayscale_png(raster))
                    proof[str(code)]=digest(raster)
                (args.typography_preview/"proof.json").write_text(json.dumps(proof,indent=2),encoding="utf-8")
                print("V3 exact canonical phone fixture:",json.dumps(proof))
        assert originals=={p.name:digest(p.read_bytes()) for p in (kit/"tf/books").iterdir()}
        if args.sharp_preview:
            args.sharp_preview.mkdir(parents=True,exist_ok=True)
            (args.sharp_preview/"native-title.raw").write_bytes((kit/"native-title.raw").read_bytes())
        report=[]
        for i in range(5 if args.large_font else 2):
            spec=edition["pages"][i]
            excerpt=json.loads((kit/"tf/books"/(spec["text"]["sha256"]+".txt")).read_bytes())["excerpt"]
            before,initial,_=placements(excerpt,0)
            page={"page":i+1,"total":6,"startOffset":spec["startOffset"],"endOffset":spec["endOffset"],
                  "sha256":spec["sha256"],"originalOrphans":before}
            sources=[("original",0,None)]
            if i<2:
                after,points,_=placements(excerpt,24)
                assert before>0 and not after
                page["sharpOrphans"]=after
                sources.append(("sharp",24,atlas))
            if args.large_font:
                _,_,steps=placements(excerpt,28,28)
                pitch=min(36,568//steps) if steps else 36
                n,_,_=placements(excerpt,28,pitch)
                assert n==0 and pitch>=28
                page.update(largeOrphans=n,largePixels=28,largeRows=steps+1,largePitch=pitch)
                sources.append(("large",28,large_atlas))
            for stage,pixels,source in sources:
                stem=f"{stage}-page-{i+1}"
                frame=(kit/(stem+".raw")).read_bytes()
                if pixels:
                    _,points,_=placements(excerpt,pixels,pitch if pixels==28 else 32)
                    assert [cp for cp,_,_ in points]==[cp for cp,_,_ in initial]
                    check_native_frame(frame,source,pixels,points)
                if args.sharp_preview:
                    (args.sharp_preview/(stem+".png")).write_bytes(grayscale_png(frame))
            report.append(page)
        if args.sharp_preview:
            (args.sharp_preview/"proof.json").write_text(json.dumps(report,indent=2))
        if args.large_font:
            print("V3 native 28px: all five text pages fit with zero punctuation orphans, unchanged preset anchors, exact native ink and no extra pixels outside the body; dense exact page falls back to 24 or original")
            print("V3 TF timing: nearby glyphs share forward reads with identical pixels, original restored at the 850 ms deadline, REC interrupts before the next glyph read")
        print("V3 native 24px: public fixture pages 1/6 and 2/6, every atlas ink pixel verified, punctuation orphans resolved, immutable corpus and anchors retained, missing/invalid atlas and incomplete paint restore original")
print("TF font provisioning, bounded-memory Chinese TXT/EPUB, starter kit, verified pages and sidecars passed.")
