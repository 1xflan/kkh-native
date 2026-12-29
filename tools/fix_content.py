"""Repair the game's places, shops and clothes, which partly depended on the server.

Records are only changed in place: none is added, removed or moved, because saved games refer to them by position.
fixes() maps each file's name hash in the pack to its repair, the form merge_content.merge() takes."""
import base64, hashlib, lzma, statistics, struct, zlib
from fix_quests import djb2, filters

NONE = djb2(b"")
# Clothes that contests, sales and special offers used to give away, and ordinary ones that were never in the shop,
# as packed sets of record numbers. Developer items, outfits for other characters and duplicates are left out.
PRIZES = {
    "girl":
        "c-rMtO=uHA7@cHk6I7Cx9wpt@A|5<w_0S$PyB4vCJ%|eNB9>m17OcJ0mRPn*@%PY*iU)-h@gO3m2ch*RZp1?r!R8>wLT%DS%_TZ1!OrUbJZF"
        "<ws-i?Zc<>#*c{}rcvwZJ+Lr578QW>IFoeN9@@I!_3r_|1!`x{2aiA<c0M{9QbpG5&xod#x;CcST}!nVFVvg$&R0Sdp5!Vbr<45Oz-ZJnePI"
        "JK7VtAJ?-2@pHU1k=%5>#8E-E66`VNs0J@EBfZQoWH-u`{?!mGVyy1M<d>gX<sZQb;X+x-aOp%V$-f$clrYb->QAa)#nbo-M!AU)omxWhX@&"
        ";3+!$ZbDwmUwH6b)#l>UEZ@LJEkn+wHsZrjN9u=2t=__o@SVzdY3*-wggbwiHLkbkD$iN4yRM_=!$c{B7o-cHCC+Ll)?eV8uDVwza&KSy5^;"
        "`MlB=@%}M{5mkp8DTp1YMrKOz0j&(Fpoq<`Pm1w+RrC4GcY=2fT!=X&@hvEHIT)ObrGVOOd#dXwg%W-%`=cg<!32xoOeyIupP&KcefU%mVkI"
        "4yrr>T4Zw+$cMRhDJWgoKsE}M_8@DLIIu@p(v8Etr043!Bd6ZAd(vYQ9X%tLyM4}?cC9#FW*Kk#V{Gm9Gna1HPuaFNDTW3RW9lSK_L1^tXe1"
        "GS5Wt)nPK%NAR#oXrhvD*!y;`}0w7E~rR}(=d@)jcene4ifD?K_F(H!JI#aG^&k2(",
    "boy":
        "c-muNzz;ZBfW(&z-jAIWHh={Te*FDk_x-;#1IK~;`|JPzfBygP|M&m@{}W?)Ai$u&puo&P31DPk5U>NY91<?hf4%6?BX0u+rbfnt9B?HPfBx"
        "?O|MUO<|9^h}mjCnn{rkWF|NZ>^eQ*8#zpuZ)zhD2qpVxqZEo@-YQGl62fP;kvCi-B1DZ}%6`(6M4{x19b_y4}X_g??rRd3H(!@$6TZbHLCA"
        "n||xy+8l|+cO>bfB*gY|KbN8{{Q>WK|Jx>`~UJ{4cKkw0pbtEa&E<(Y#ag%Y7jw(KR<s1{qz6+-uv73;|xCl$pdjx",
}
BASICS = {
    "girl":
        "c-muN7#QHdz)-WVkC%|LiU-U$7#es8o7do>z=S5mM4U?w{AXquNZ<f*KhU`iIMuBAS#r}hfsLS9f0!T0e;}yp#Q*<=8UGmZD`F(eGYy;dvAU"
        "9vSpddVASrgJ3LgBgzkBAp0AYpf>2@*<|JaG~a3jM3ejp7ol!FXM2@tJv0*5Jc&;o+4;y3_IQz*gPAZWYxYn==OBhLgNPnZS6W=I-LXn?tY0"
        "mCRj1pqolCe8",
    "boy":
        "c-muNfB*#s5<mk7!-MzF`O$?Bu_AFC7#W5daA^81fho#DWcWO==V4%Cuz4^ChsT-l=w&0qbpV^q30(",
}
# Clothes on show that only came in gift boxes nobody receives any more.
GIFTS = {
    "girl":
        "c-muNAQ4zFGK>N=AOpl7<VTpNE$D5XInyu*w9(u%Gywp{Fak#",
    "boy":
        "c-muNzzYtrG0+PX0P!DsSX4&^Gcw4~bAb5)BL!9h0JlQ~y#",
}
# Clothes, hair and make-up of 2021 and 2022 whose pictures come from content/art-2022.blpk. Without it they stay hidden.
PICTURED = {
    "girl":
        "c-rlgF-`+95Je42LAf``Rmcf)1Wteu2UuKih}<F<h`?n^N{R?3JyKk(kVV$x$9PxiC=v-#M10Be*Pr<_W6O5#WK0gE`6+sROo_|p<Zc)4OmO"
        "vUmHzrl8uyQLdx6d5`2Rj2Yr&U!j=V>-^+J!Z=cZqwO2wut1r2l&Nw@JsDT(JK5yB=d2uLq?P|OOwH?ptJRBR<sBEjN5w4@z#TE3oKHWgnD#"
        "JX`WmO2Wx&Ti;!N$OwL`5{&=yj5*xEl1R$0<T?22Vq%iYz>duPi<`ZWITmLU!2<xT&Lggq}-A",
    "boy":
        "c-muN7zIND$N>NW$N(P",
}
# Clothes on show whose pictures were never shipped. content/art-2022.blpk has them.
NO_ART = {djb2(n.encode()) for n in """
    k_newwillow_girl_hair k_newwillow_girl_dress k_newwillow_girl_shoes k_gold_braid_girl_hair k_werewolfbabe_girl_eyebrow
    k_allypride_girl_accessory_sfx k_allypride_boy_accessory_sfx k_newdirk_boy_tops k_newdirk_boy_pants
    k_zodiac_libra_girl_accessorybody k_zodiac_scorpio_girl_accessorybody k_zodiac_sagittarius_girl_accessorybody
    k_zodiac_capricorn_girl_accessorybody k_zodiac_aquarius_girl_accessorybody k_zodiac_pisces_girl_accessorybody""".split()}
# A door opens when the saved value it names is set. These named one that nothing sets.
DOORS = {
    0x2C2F01BA: 0x0BC40AD9,  # So Chic, Hamptons: the player owns it, like the doors below
    0x12BAA1AC: 0x1A953FA1,  # gallery, Venice
    0xF7111EF2: 0xC6C438E1,  # casino, Monaco
    0xF8F25D11: 0x620433D0,  # bar, Prague
    0xF09BCDBE: 0x3B3C445D,  # perfumery, Lisbon
    0x66834171: 0x2A0C4409,  # ski resort, St. Moritz
    0x8C47898B: NONE,  # Muse Magazine, Rio: always open, like the two below
    0x90649BA8: NONE,  # PopGlam, Rio
    0x25892289: NONE,  # PopGlam, Cape Town
    0x7019A91A: NONE,  # Maria's office: both ways out stayed locked, so nobody who went in could leave
}
TIPS = 0xE4DF42DE
TEXT = 0xA414391C
TEST_BOXES = 0x60B35D58, 0x5B001FC9  # "Project Event Test" gift boxes

def unpack(blob, kind):
    size, props, dictionary = struct.unpack_from("<IBI", blob, 0x2C)
    if blob[:8] != kind or not size >> 31:
        raise SystemExit("unexpected content file")
    decoder = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=filters(props, dictionary))
    return bytearray(decoder.decompress(blob[0x35:], size & 0x7FFFFFFF))

def repack(blob, data):
    """Compress data again under the file's own header, which holds its size, djb2 hash and MD5."""
    props, dictionary = struct.unpack_from("<BI", blob, 0x30)
    out = bytearray(blob[:0x35]) + lzma.compress(bytes(data), lzma.FORMAT_RAW, filters=filters(props, dictionary))
    struct.pack_into("<II", out, 0x0C, djb2(data), len(out) - 0x2C)
    out[0x18:0x28] = hashlib.md5(data).digest()
    return bytes(out)

def numbers(packed):
    bits = zlib.decompress(base64.b85decode(packed))
    return [i for i in range(8 * len(bits)) if bits[i >> 3] >> (i & 7) & 1]

def clothes(gender, first, count, pictured=False):
    """A record is 0x20c bytes: +0 name, +8 type, +0x10 hidden, +0x14 price in cash, stars and diamonds, +0x1fc gift box."""
    def fix(blob):
        blob = bytes(blob)
        data = unpack(blob, b"BLFFSTCD")
        if struct.unpack_from("<I", data, 8)[0] != count:
            raise SystemExit("unexpected clothes file")
        get = lambda i, at, n=1: struct.unpack_from("<%dI" % n, data, first + 0x20C * i + at)
        put = lambda i, at, *v: struct.pack_into("<%dI" % len(v), data, first + 0x20C * i + at, *v)
        shop = {}
        for i in range(count):
            cash, stars, _ = get(i, 0x14, 3)
            if not get(i, 0x10)[0] and cash | stars:
                shop.setdefault(get(i, 8)[0], ([], []))[not cash].append(cash or stars)

        def price(i, basic):
            """What the shop asks for the same kind of item: cash for basics if it sells some for cash, else stars."""
            cash, stars = shop.get(get(i, 8)[0], ([], []))
            if basic and len(cash) > 3:
                put(i, 0x14, int(statistics.median(cash)), 0, 0)
            else:
                put(i, 0x14, 0, int(statistics.median(stars or [40])), 0)

        prizes, basics, gifts = (numbers(x[gender]) for x in (PRIZES, BASICS, GIFTS))
        prizes += numbers(PICTURED[gender]) if pictured else []
        for i in prizes + basics:
            if get(i, 0x10)[0] != 1:
                raise SystemExit("the clothes are not in the expected order")
            put(i, 0x10, 0)
            if not any(get(i, 0x14, 3)):
                price(i, i in basics)
        for i in gifts:
            price(i, False)
        for i in prizes + basics + gifts:
            if 3 <= get(i, 0x1FC)[0] <= 6:
                put(i, 0x1FC, 0)
        for i in range(count):
            if get(i, 0)[0] in NO_ART and not pictured:
                put(i, 0x10, 1)
        return repack(blob, data)
    return fix

def script(command, expected, change):
    """Run change(values) on each such command. Every parameter is a number, or a string given as 8 bytes."""
    def fix(blob):
        blob = bytes(blob)
        data, at, done = unpack(blob, b"BLFFSTCB"), 8, 0
        for _ in range(struct.unpack_from("<I", data)[0]):
            name, _, n = struct.unpack_from("<III", data, at)
            types = struct.unpack_from("<%dI" % n, data, at + 12)
            at += 12 + 4 * n
            if name == command:
                where, p = [], at + 4
                for t in types:
                    where.append(p)
                    p += 4 if t else 8
                old = [struct.unpack_from("<I", data, p)[0] for p in where]
                new = change(list(old))
                for p, a, b in zip(where, old, new):
                    if a != b:
                        struct.pack_into("<I", data, p, b)
                done += old != new
            at += 4 + struct.unpack_from("<I", data, at)[0]
        if done != expected:
            raise SystemExit("unexpected content script")
        return repack(blob, data)
    return fix

def door(v):
    v[5] = DOORS.get(v[5], v[5])
    return v

def furniture(v):
    """Sell the holiday decorations all year: 19 and 20 are the first and last day on sale."""
    if v[20]:
        v[19] = v[20] = 0
    return v

def box(v):
    """End the test boxes long ago."""
    if v[0] in TEST_BOXES:
        v[7:9] = 1, 2
    return v

def story(v):
    """Two stories claim chapters that were never made, so they waited for them for ever and never offered a replay."""
    v[3] = {0xAED87F7B: 4, 0xAED87F7C: 2}.get(v[0], v[3])  # Modern Guide to Love, Cape Town Confessions
    return v

def chapter(v):
    """No K-Stars and no day of waiting to open a chapter."""
    v[5] = v[8] = 0
    return v

def stories(blob):
    return script(0x42100656, 18, chapter)(script(0x84B3F3CE, 2, story)(blob))

IF, SHOW, HIDE, BUTTON = 0x597834, 0x7C9DE846, 0x7C97E2DF, 0xF4FF5D81

def vip_page(blob):
    """Everyone is a Gold member for free, so no terms about monthly charges on the first visit, and no links to them."""
    blob = bytes(blob)
    data, at, done = unpack(blob, b"BLFFSTCB"), 8, 0
    for _ in range(struct.unpack_from("<I", data)[0]):
        name, _, n = struct.unpack_from("<III", data, at)
        p = at + 12 + 4 * n + 4  # the first value; numbers take 4 bytes
        first = struct.unpack_from("<I", data, p)[0] if n else 0
        if name == IF and first == 0x13061B9B:  # "terms not seen yet"
            struct.pack_into("<I", data, p + 8, 99)
            done += 1
        elif name in (SHOW, BUTTON) and first in LINKS:
            struct.pack_into("<I", data, at, HIDE)
            done += 1
        at = p + struct.unpack_from("<I", data, p - 4)[0]
    if done != 10:
        raise SystemExit("unexpected VIP page")
    return repack(blob, data)

def settings(blob):
    """No sign-in buttons and no subscription to manage."""
    blob = bytes(blob)
    data, at, done = unpack(blob, b"BLFFSTCB"), 8, []
    signed_in, services, hidden = 0xDCA26A61, 0x0FA9DAD4, False
    # The page hides three things it no longer has: hide the Facebook words and picture and the subscription words instead.
    spare = {0xFCC353CA: 0xD2FE3066, 0xEE947079: 0x9B01969D, 0x384B1119: 0x0B0BC771}
    for _ in range(struct.unpack_from("<I", data)[0]):
        name, _, n = struct.unpack_from("<III", data, at)
        p = at + 12 + 4 * n + 4
        v = list(struct.unpack_from("<3I", data, p)) if name in (IF, BUTTON) else []
        if name == HIDE and struct.unpack_from("<I", data, p)[0] in spare:
            struct.pack_into("<I", data, p, spare[struct.unpack_from("<I", data, p)[0]])
            done.append(at)
        if name == BUTTON and v[:2] == [0x2C57B5D7, 0x319EEB46]:  # Facebook: hide its two halves, one per block
            struct.pack_into("<I", data, at, HIDE)
            struct.pack_into("<I", data, p, v[len(done)])
            done.append(at)
        elif name == IF:
            # Both Facebook blocks run while signed out, the block that hides the rest always does, and the others never.
            change = {(signed_in, 1): (signed_in, 0), (services, 1): (services, 99), (0x864AD599, 1): (services, 99),
                      (0x0D73FB22, 1): (services, 99 if hidden else 1)}.get((v[0], v[2]))
            if change:
                hidden |= v[0] == 0x0D73FB22
                struct.pack_into("<I", data, p, change[0])
                struct.pack_into("<I", data, p + 8, change[1])
                done.append(at)
        at = p + struct.unpack_from("<I", data, p - 4)[0]
    if len(done) != 10:
        raise SystemExit("unexpected settings page")
    return repack(blob, data)

def shop(blob):
    """The shop no longer promises to remove adverts with a purchase."""
    blob = bytes(blob)
    data = unpack(blob, b"BLFFSTCB")
    old, new = (struct.pack("<I", x) for x in (SHOW, HIDE))
    if data.count(old) != 3 or data.count(struct.pack("<I", 0x03C28C5B)) != 5:
        raise SystemExit("unexpected shop page")
    return repack(blob, data.replace(old, new))

# The words and frames of the info, privacy and terms links.
LINKS = 0x4DB3DB7C, 0xD7843EB3, 0xD89346C6, 0x4A5C483D, 0x1225377F, 0xAC2E9496

def tips(blob):
    """Tips on the loading screen. The new text may not be longer."""
    blob = bytes(blob)
    data = unpack(blob, b"BLFFBLLS")
    old, new = b"Buy stars or cash from the Starshop to remove ads.", b"Stars, cash, energy and gems are free in the shop"
    if data.count(old) != 3:
        raise SystemExit("unexpected tips")
    return repack(blob, data.replace(old, new.ljust(len(old), b"\0")))

def text(blob):
    """The fame level windows asked the player to share on Facebook, nobody subscribes any more, and Glu's support is gone.
    The new text may not be longer."""
    blob = bytes(blob)
    data = unpack(blob, b"BLFFBLLS")
    for old, new, count in (
            (b"Share the news with your friends on Facebook and make the A", b"Keep working and make the A", 2),
            (b"Share the news with your friends on Facebook. You're almost", b"Keep going. You're almost", 1),
            (b"Share the news with your friends on Facebook!\0", b"Keep going!\0", 1),
            (b"You are currently subscribed as a", b"You have every benefit of a", 3),
            (b"CUSTOMER CARE\0", b"REPORT A BUG\0", 1),
            (b"We are here to help, please visit our support site http://www.glu.com/support to contact us.",
             b"Adapted by 1xflan.\n\nFound a bug or a problem? Reach out to 0xflan on Discord.", 3)):
        if data.count(old) != count:
            raise SystemExit("unexpected text")
        while old in data:
            start = data.index(old)
            end = data.index(b"\0", start)
            line = data[start:end].replace(old.rstrip(b"\0"), new.rstrip(b"\0"))
            data[start:end] = line.ljust(end - start, b"\0")
    return repack(blob, data)

def wardrobe(pictured):
    return {b"girl.stcd": clothes("girl", 0x3CA4, 10558, pictured), b"boy.stcd": clothes("boy", 0x16DC, 3406, pictured)}

SCRIPTS = {
    b"iap_refresh.stcb": shop,
    b"entrances.stcb": script(0x2BBA0FDD, 3, door),
    b"entrances2.stcb": script(0x2BBA0FDD, 1, door),
    b"entrances6.stcb": script(0x2BBA0FDD, 1, door),
    b"entrances7.stcb": script(0x2BBA0FDD, 5, door),
    b"entrances8.stcb": script(0x2BBA0FDD, 2, door),
    b"furniture6.stcb": script(0xEA908F91, 3, furniture),
    b"furniture7.stcb": script(0xEA908F91, 7, furniture),
    b"furniture8.stcb": script(0xEA908F91, 33, furniture),
    b"stories_data.stcb": stories,
    b"iap_showvip_android.stcb": vip_page,
    b"settings.stcb": settings,
    b"legendary_gacha_male1.stcb": script(0x13EAAB0F, 2, box),
}

def fixes(old_art, new_art=False):
    """The clothes put on sale need the art from the 12.2.1 APK, and some the pack of extract_art.py. Without it they are left alone."""
    return {TIPS: tips, TEXT: text} | {djb2(name): fix for name, fix in {**SCRIPTS, **(wardrobe(new_art) if old_art else {})}.items()}
