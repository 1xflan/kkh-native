"""Pictures for the gift boxes and for the people and brands in the feed and on the phone. The game downloaded these
from its server and neither APK has them, so the boxes were invisible and the rest had gaps.
They are drawn here from simple shapes, under the names the game asks for.

files() maps each name hash to a finished picture file, the form merge_content.merge() takes as new."""
import hashlib, lzma, math, struct
from fix_quests import djb2, filters

SIZE = 138  # the game leaves this much room for each box
INK = (38, 26, 34)
DATE = 0x63B0CD00  # January 2023. The game skips files older than it expects.

# Shapes: functions that give the distance from a point to the edge, negative inside.
def rect(cx, cy, w, h, r=0):
    def d(x, y):
        a, b = abs(x - cx) - w / 2 + r, abs(y - cy) - h / 2 + r
        return math.hypot(max(a, 0), max(b, 0)) + min(max(a, b), 0) - r
    return d

def oval(cx, cy, w, h, turn=0):
    c, s, k = math.cos(math.radians(turn)), math.sin(math.radians(turn)), min(w, h) / 2
    def d(x, y):
        x, y = x - cx, y - cy
        return (math.hypot((x * c + y * s) * 2 / w, (y * c - x * s) * 2 / h) - 1) * k
    return d

def polygon(*p):
    def d(x, y):
        best, inside = 1e9, False
        for (ax, ay), (bx, by) in zip(p, p[1:] + p[:1]):
            ex, ey, wx, wy = bx - ax, by - ay, x - ax, y - ay
            t = max(0, min(1, (wx * ex + wy * ey) / (ex * ex + ey * ey)))
            best = min(best, math.hypot(wx - ex * t, wy - ey * t))
            if (ay > y) != (by > y) and x < ax + (y - ay) * ex / ey:
                inside = not inside
        return -best if inside else best
    return d

def star(cx, cy, r, inner=0.5):
    return polygon(*[(cx + (r if i % 2 == 0 else r * inner) * math.sin(math.pi * i / 5),
                      cy - (r if i % 2 == 0 else r * inner) * math.cos(math.pi * i / 5)) for i in range(10)])

def line_art(strokes, thick):
    """The strokes of a letter, each a list of points."""
    pairs = [p for s in strokes for p in zip(s, s[1:])]
    def d(x, y):
        best = 1e9
        for (ax, ay), (bx, by) in pairs:
            ex, ey, wx, wy = bx - ax, by - ay, x - ax, y - ay
            t = max(0, min(1, (wx * ex + wy * ey) / (ex * ex + ey * ey)))
            best = min(best, math.hypot(wx - ex * t, wy - ey * t))
        return best - thick / 2
    return d

def cover(shape, grow=0, size=SIZE):
    """How much of each pixel the shape covers, for the pixels it touches."""
    out = {}
    for y in range(1, size - 1):
        for x in range(1, size - 1):
            a = min(1, max(0, 0.5 + grow - shape(x + 0.5, y + 0.5)))
            if a:
                out[y * size + x] = a
    return out

def picture(name, layers, size=SIZE):
    """Paint (cover, colour) layers over each other and pack them the way the game stores a picture."""
    pixels = [(0.0, 0.0, 0.0, 0.0)] * (size * size)
    for mask, colour in layers:
        for i, a in mask.items():
            r, g, b, under = pixels[i]
            alpha = a + under * (1 - a)
            pixels[i] = (*((c * a + u * under * (1 - a)) / alpha for c, u in zip(colour, (r, g, b))), alpha)
    data = bytearray(struct.pack("<2I2f6I8fI", 0, 0, size, size, djb2(name.encode()), 5, 0, 0, size, size,
                                 0, 0, size, 0, 0, size, size, size, 1))
    # From the bottom row up, with four bits each of red, green, blue and alpha. Clear pixels are white.
    for y in reversed(range(size)):
        for r, g, b, a in pixels[y * size:(y + 1) * size]:
            r, g, b = (r, g, b) if a else (255, 255, 255)
            data += struct.pack("<H", round(r / 17) << 12 | round(g / 17) << 8 | round(b / 17) << 4 | round(a * 15))
        data += bytes(-len(data) % 4)
    packed = lzma.compress(bytes(data), lzma.FORMAT_RAW, filters=filters(0x65, 1 << 17))
    return struct.pack("<8s4I16s2IBI", b"BLFFBLSP", 5, djb2(data), len(packed) + 9, 1, hashlib.md5(data).digest(),
                       DATE, len(data) | 1 << 31, 0x65, 1 << 17) + packed

def shade(colour, by):
    return tuple(max(0, min(255, c * by)) for c in colour)

WHITE, GOLD, BLACK = (250, 248, 246), (222, 180, 92), (44, 40, 46)
RED, GREEN, PINK, PURPLE = (200, 40, 52), (36, 120, 72), (240, 142, 172), (128, 84, 168)
BLUE, SILVER, BRONZE, ORANGE, TEAL = (96, 142, 206), (192, 196, 206), (188, 124, 76), (236, 128, 40), (60, 160, 164)
BLUSH = (246, 224, 220)
# name: panel, box, ribbon
STYLES = {
    "white": (BLUSH, WHITE, GOLD), "xmas": (GREEN, RED, GOLD), "vip": (BLACK, BLACK, GOLD), "black": (SILVER, BLACK, GOLD),
    "gold": (WHITE, GOLD, WHITE), "anniversary": (PINK, WHITE, PINK), "date": (RED, PINK, WHITE), "fashion": (PURPLE, PINK, BLACK),
    "halloween": (PURPLE, ORANGE, BLACK), "kim_bday": (PINK, GOLD, WHITE), "kudos": (TEAL, WHITE, TEAL),
    "new_years": (BLACK, SILVER, GOLD), "project": (BLUE, WHITE, BLUE), "squads": (TEAL, PURPLE, WHITE), "sys": (BLUSH, PINK, WHITE),
    "sys_bronze": (BLUSH, BRONZE, WHITE), "sys_silver": (BLUSH, SILVER, WHITE), "throwback": (BLUE, ORANGE, WHITE),
    "valentines": (PINK, RED, WHITE), "mega_1": (None, BLUE, GOLD), "mega_2": (None, GREEN, GOLD), "mega_3": (None, PURPLE, GOLD),
    "mega_4": (None, RED, GOLD), "mega_5": (None, BLACK, GOLD), "mega": (BLUSH, None, None),
}

# Letters on a grid four wide and six high.
LETTERS = {letter: [[(int(p[0]), int(p[1])) for p in stroke.split(",")] for stroke in strokes.split()] for letter, strokes in {
    "a": "06,20,46 14,34", "b": "00,06,36,45,44,33,03 00,30,41,42,33", "c": "41,30,10,01,05,16,36,45", "d": "00,06,26,44,42,20,00",
    "e": "40,00,06,46 03,33", "f": "40,00,06 03,33", "g": "41,30,10,01,05,16,36,45,43,23", "h": "00,06 40,46 03,43", "i": "20,26",
    "j": "30,35,26,16,05", "k": "00,06 40,03,46", "l": "00,06,46", "m": "06,00,23,40,46", "n": "06,00,46,40",
    "o": "10,01,05,16,36,45,41,30,10", "p": "06,00,30,41,42,33,03", "q": "10,01,05,16,36,45,41,30,10 24,46",
    "r": "06,00,30,41,42,33,03 23,46", "s": "41,30,10,01,02,13,33,44,45,36,16,05", "t": "00,40 20,26", "u": "00,05,16,36,45,40",
    "v": "00,26,40", "w": "00,16,23,36,40", "y": "00,23,40 23,26", "z": "00,40,06,46", "1": "11,20,26", "0": "10,01,05,16,36,45,41,30,10",
}.items()}
BADGE = 65
# The people and brands in caller_tweet_icons.stcb.
ACCOUNTS = """
    10ax alejandros_icon alt_icon anna_icon atlantic_icon awards_icon bird_icon black_rabbit_icon blue_mist_spa brand_manager_icon
    brazen_icon brewpalms_icon britannia_ballroom_icon brooklyn_vip_icon cafe_hofburg_icon casadevidrio_icon central_park_icon
    chateaunuit_icon chevier_icon club_donatella_icon club_tulip_icon czarina_icon delphine_icon die_konigliche_icon
    dublin_brewery_icon el_canario_icon eleganza_icon epik_icon erika_jayne_icon femme_icon ganzervelt_icon glamm_icon hashtag
    jbn_icon jenn_icon jonathan_icon josephs_cove_icon jules_adler_icon k_world_icon kalinda_icon karl_icon kendall_icon
    kenji_hashimoto_icon khloe_icon kikladhes_icon kim_icon kinsey_icon kourtney_icon kris_icon kylie_icon larue_icon lavish_icon
    lif_icon mall_of_dubai_icon manager_icon mario_icon maya_icon metropolitan_icon miraggio_icon mirimount_icon
    mirimount_prague_icon monaco_casino_icon monstrobull_center_icon muse_icon nakayama_icon natalia_icon nene_icon nikolai_icon
    oak_icon olivier_icon pageant_mom_icon palais_des_congres_de_cannes_icon panino_icon perez_icon player_bar_prague_icon
    player_perfumery_icon pop_glam_barcelona_icon pop_glam_bora_bora_icon pop_glam_cape_town_icon pop_glam_dublin_icon
    pop_glam_monaco_icon pop_glam_papagayo_icon pop_glam_rio_icon pop_glam_santa_monica_icon pop_glam_tokyo_icon popflix_icon
    popglam_aus_icon popglam_havana_icon popglam_iceland_club_icon popglam_icon popglam_malibu_icon popglam_reykjavik_icon
    popglam_santa_barbara_icon publicist_icon raja_motion_pictures_icon ray_icon real_estate_agent_icon restaurant_asadaux_icon
    revolution_sushi_bar_icon rival_manager_icon rivalcouplefemale_icon rivalcouplemale_icon rivalfemale_icon rivalfemale_new_icon
    rivalmale_icon rivalmale_new_icon river_ranch_icon rom_icon salon_icon santa_monica_icon shinjuku_gyoen_icon
    shoreline_grill_icon sky_restaurant_icon so_chic so_chic_london_icon so_chic_san_diego_icon starstyle_icon stuntwoman_icon
    tajni_icon tavrn_icon teatro_icon tendenza_icon the_swan theatre_des_ceremonies_icon theatre_des_films_icon theia_icon
    trendstyle_icon unity_icon vail_ski_resort_icon venice_gallery_icon villa_jardin_icon vineyard_icon yacht_club_icon
    zuhri_icon""".split()

# People, who also phone. The phone shows their picture the other way round, so they get an outline instead of letters.
PEOPLE = """
    anna brand_manager delphine erika_jayne jenn jonathan jules_adler kalinda karl kendall kenji_hashimoto khloe kim kinsey kourtney
    kris kylie manager mario maya natalia nene nikolai olivier pageant_mom perez publicist ray real_estate_agent rival_manager
    rivalcouplefemale rivalcouplemale rivalfemale rivalfemale_new rivalmale rivalmale_new stuntwoman tajni theia zuhri""".split()

def badges():
    """A round badge for each account: an outline for a person, one or two initials for anything else."""
    middle = BADGE / 2
    ring, disc = cover(oval(middle, middle, 61, 61), 0, BADGE), cover(oval(middle, middle, 56, 56), 0, BADGE)
    colours = RED, GREEN, PURPLE, BLUE, BRONZE, TEAL, BLACK, (214, 98, 140), (226, 116, 44), (70, 84, 140)
    head, body = cover(oval(middle, 25, 19, 22), 0, BADGE), cover(oval(middle, 57, 41, 38), 0, BADGE)
    person = {i: max(head.get(i, 0), min(body.get(i, 0), disc[i])) for i in {*head, *body} if i in disc}
    text = {}
    for account in ACCOUNTS:
        name = "tweet_" + account
        colour = colours[djb2(name.encode()) % len(colours)]
        if account.removesuffix("_icon") in PEOPLE:
            yield name, [(ring, GOLD), (disc, colour), (person, WHITE)]
            continue
        words = account.removesuffix("_icon").replace("popglam", "pop_glam").split("_")
        initials = "".join(w[0] for w in words if w not in ("the", "des", "of"))[:2]
        if initials not in text:
            wide, high = (20, 28) if len(initials) == 1 else (15, 22)
            left = middle - wide / 2 if len(initials) == 1 else middle - wide - 3.5
            strokes = [[(left + n * (wide + 7) + x * wide / 4, middle - high / 2 + y * high / 6) for x, y in stroke]
                       for n, letter in enumerate(initials) for stroke in LETTERS[letter]]
            text[initials] = cover(line_art(strokes, 5 if len(initials) == 1 else 4), 0, BADGE)
        yield name, [(ring, GOLD), (disc, colour), (text[initials], WHITE)]

def files():
    whole = rect(69, 69, 130, 130, 14)
    edge, face, line, inside = cover(whole), cover(whole, -2), cover(whole, -6), cover(whole, -7.5)
    body, lid = rect(69, 88, 74, 48, 4), rect(69, 60, 86, 20, 4)
    loops = [oval(51, 38, 36, 21, 25), oval(87, 38, 36, 21, -25)]
    knot, down, across = oval(69, 46, 15, 13), rect(69, 88, 15, 48), rect(69, 60, 17, 20)
    parts = [body, lid, *loops, knot]
    outline = [cover(p, 2.5) for p in parts]
    body, lid, left, right, knot, down, across = (cover(p) for p in (body, lid, *loops, knot, down, across))
    holes = [cover(oval(51, 38, 19, 7, 25)), cover(oval(87, 38, 19, 7, -25))]
    shadow = cover(rect(69, 73, 74, 6))
    pictures = {}
    for name, (panel, box, ribbon) in STYLES.items():
        if panel:
            pictures["panel_" + name] = [(edge, GOLD), (face, panel), (line, GOLD), (inside, shade(panel, 1.03))]
        if box:
            pictures["giftbox_" + name] = [(o, INK) for o in outline] + [
                (body, shade(box, 0.93)), (down, shade(ribbon, 0.93)), (shadow, shade(box, 0.75)), (lid, box), (across, ribbon),
                (left, ribbon), (right, ribbon), (holes[0], shade(ribbon, 0.62)), (holes[1], shade(ribbon, 0.62)), (knot, shade(ribbon, 0.88))]
    coin = star(69, 72, 56)
    pictures["star"] = [(cover(coin, 3), INK), (cover(coin), GOLD), (cover(star(69, 72, 42)), (252, 222, 140))]
    note, back = rect(66, 76, 100, 54, 6), rect(74, 62, 100, 54, 6)
    dark, light = (64, 134, 74), (134, 194, 122)
    pictures["cash"] = [(cover(back, 3), INK), (cover(back), dark), (cover(note, 3), INK), (cover(note), light),
                        (cover(note, -5), dark), (cover(note, -7), light), (cover(oval(66, 76, 34, 34)), dark),
                        (cover(oval(66, 76, 24, 24)), (206, 234, 190))]
    bolt = polygon((82, 12), (34, 76), (64, 76), (52, 126), (104, 56), (74, 56))
    pictures["energy"] = [(cover(bolt, 3.5), INK), (cover(bolt), GOLD), (cover(bolt, -5), (252, 222, 140))]
    gem = polygon((38, 30), (100, 30), (124, 58), (69, 118), (14, 58))
    pictures["diamond"] = [(cover(gem, 3), INK), (cover(gem), (150, 206, 236)),
                           (cover(polygon((38, 30), (100, 30), (92, 58), (46, 58))), (222, 242, 252)),
                           (cover(polygon((14, 58), (46, 58), (69, 118))), (112, 172, 216)),
                           (cover(polygon((124, 58), (92, 58), (69, 118))), (92, 150, 202))]
    drop = [polygon((69, 14), (100, 68), (38, 68)), oval(69, 82, 72, 72)]
    pictures["color_dye"] = [(cover(p, 3), INK) for p in drop] + [(cover(p), SILVER) for p in drop] + [  # the game tints it
        (cover(oval(69, 90, 48, 44)), (150, 150, 156)), (cover(oval(56, 74, 12, 20, 20)), WHITE)]
    return {djb2(name.encode() + b".blsp"): picture(name, layers) for name, layers in pictures.items()} | {
        djb2(name.encode() + b".blsp"): picture(name, layers, BADGE) for name, layers in badges()}
