"""Restart the stories whose opening talks were only ever sent by the game's server.

quests.blqt holds every talk, but for about 300 stories the talk that begins them, or a link in the
middle, is missing. This walks each story from its first step, finds where it can go no further, and
adds the smallest thing that lets it continue: a short phone call from Simon with a to-do entry, or a
step change on an existing talk. Records are only ever appended, so nothing already saved moves.

About a hundred of those lost talks also booked a job, and the story's people stand only at that job.
The jobs are still in the game, so Simon books them again (GIGS). His calls come one story at a time, in
level order: each waits for the game's own calls and for a pause (PAUSE) after the one before."""
import calendar, re, struct
from collections import Counter, defaultdict
from seasons import DATED, STORIES, GREETINGS

SIZES = [(0, 4), (4, 16), (5, 4), (6, 4), (1, 32), (2, 32), (3, 32), (7, 12), (8, 12), (9, 12), (10, 8), (11, 8),
         (12, 8), (13, 8), (14, 12), (15, 4), (16, 4), (17, 16), (18, 92), (19, 152), (20, 92), (21, 132), (22, 16)]
GOALS_ACT, FAIL_ACT, OPT_ACT, COND, GOAL, TODO, OPT, CHAT, GROUP = 7, 8, 9, 14, 18, 19, 20, 21, 22
GIVE_TODO, START_JOB, FINISH_GOAL, TIMER = 0, 9, 31, 41  # event kinds
GO = 3  # event: go to a place
FINISH_JOB, VISIT, SPEAK = 1, 5, 29  # goal kinds
NONE = 0xFFFFFFFF

def djb2(s):
    h = 5381
    for x in s.encode():
        h = (h * 33 + x) & 0xFFFFFFFF
    return h

LEVEL, DATE, MALE, VIP = 0xFFE857E9, djb2("date_today"), djb2("player_male"), 0x1D0F9ABA
# What this version's tutorial leaves behind (some steps were only shipped for other tutorial versions), and the
# top VIP membership, Gold, which every player has. Bronze and Silver have their own copies of the Gold talks.
BRONZE, SILVER, GOLD = 0xBD1C6E56, 0xF971959B, 0xA3F7542C
FLAGS = {0x7B2CA3C2: 2, 0x7B43F3B8: 1, VIP: 1, BRONZE: 0, SILVER: 0, GOLD: 1, 0xD4500F67: 1, 0x2D196713: 1, 0x303DD588: 1}
NOW = 1798182000

# Values the program or its other files set, so a talk waiting for one is not stuck.
ENGINE = {
    0x012B2F87, 0x028781F5, 0x04A8189D, 0x05D8DA34, 0x087B31ED, 0x09123AFC, 0x094C4B15, 0x0C4EF936, 0x0D73FB22,
    0x0F4D5294, 0x112B0D0E, 0x11E47488, 0x144C6599, 0x1509D525, 0x16BD0899, 0x16F10C08, 0x1ABC95CA, 0x1AC01CF5,
    0x1DD4421D, 0x1E3FBC07, 0x1E3FF1E3, 0x1E837855, 0x20F8E02A, 0x211DD809, 0x2588C1D2, 0x25A933D3, 0x29DC9016,
    0x2A4592F0, 0x2D196713, 0x31B7B259, 0x32A1817F, 0x346703F1, 0x354F2B70, 0x36497F6A, 0x364D55F0,
    0x3650141D, 0x39120ABA, 0x39DD1D54, 0x3A9CFB02, 0x3F535888, 0x3F8F9243, 0x3FC3396E, 0x40AFC2E5, 0x44625B04,
    0x457D2DB6, 0x4755BF7E, 0x48E5803F, 0x4A1D31EA, 0x4D0FE037, 0x4E202ABD, 0x52DA6B08, 0x57FAED12, 0x5815CCAF,
    0x58E99D8B, 0x59BF3F9D, 0x5B1891D1, 0x5B372075, 0x5F09A2F3, 0x60E451D7, 0x660C0CFD, 0x6AB91E2B, 0x6B5B8848,
    0x6F264BE0, 0x70A11588, 0x72073E31, 0x73280943, 0x76A1A9C9, 0x7780F149, 0x77E8DBD4, 0x79D9D4C0, 0x79EED5AE,
    0x7A2F37A8, 0x7B43F3B8, 0x7C9B47F5, 0x7EAC4C0A, 0x855B7FA8, 0x87636452, 0x886E2F34, 0x88C1E3C5, 0x8D69CCDE,
    0x8D80ADA6, 0x8E8C0508, 0x8FC5DB86, 0x919E802E, 0x92E49B83, 0x9473119C, 0x967E0E1F, 0x975E2ECD, 0x9B56BEFE,
    0x9B5AD174, 0x9B68BFEE, 0x9BFF8875, 0x9D10FF5C, 0x9FED4469, 0xA328839A, 0xA361BE47, 0xA3F7542C, 0xA51A13E5,
    0xA643067D, 0xA755F0ED, 0xAD222B0A, 0xADB93470, 0xAE8764A7, 0xB0D9F095, 0xB22F30F5, 0xB535034C, 0xB66BE128,
    0xB6F71BB7, 0xBCFBF2CC, 0xBD1C6E56, 0xBDC9DF4E, 0xC27ECC85, 0xC4C489C9, 0xC95B7F71, 0xC9902B1C, 0xCA150088,
    0xCBF4539D, 0xCE470B11, 0xCE680896, 0xCE98321E, 0xCF18B3E8, 0xD1791C6A, 0xD2A6870C, 0xD521FBFA, 0xD5C4EC58,
    0xD6EE873C, 0xD73A104B, 0xD77D992B, 0xDDDA41F2, 0xDE388B3C, 0xDEC24FF5, 0xDEC679F0, 0xE85DF7D2, 0xEA2493EA,
    0xEB77EC6C, 0xEF8D65CC, 0xEFA9370E, 0xEFF151D6, 0xF45EA671, 0xF971959B, 0xF9799FE9, 0xFAED7000, 0xFC40466C,
    0xFFE857E9}

def signed(x):
    return x - (1 << 32) if x >> 31 else x

class Quests:
    def __init__(self, data):
        self.count = list(struct.unpack_from("<23I", data, 0)); at = 0x5C; self.t = {}
        for i, size in SIZES:
            n = self.count[i]
            self.t[i] = [list(x) for x in struct.iter_unpack("<%dI" % (size // 4), data[at:at + n * size])]
            at += n * size
        if data[at:at + 4] != b"BLST" or struct.unpack_from("<I", data, at + 4)[0] != len(data) - at - 8:
            raise SystemExit("unexpected layout in the quest file")
        self.text = bytearray(data[at + 8:])
        self.entry = max(f + n for _, n, f, _ in self.t[GROUP])
        self.todo = {}
        for k, g in enumerate(self.t[TODO]):
            self.todo.setdefault(g[0], k)
        self.report = []

    def pack(self):
        out = [struct.pack("<23I", *[len(self.t[i]) for i in range(23)])]
        for i, size in SIZES:
            out.append(b"".join(struct.pack("<%dI" % (size // 4), *x) for x in self.t[i]))
        return b"".join(out) + b"BLST" + struct.pack("<I", len(self.text)) + bytes(self.text)

    def s(self, at):
        return self.text[at:self.text.index(0, at)].decode("latin1")
    def add_text(self, s):
        self.text += s.encode("latin1", "replace") + b"\0"
        return len(self.text) - len(s.encode("latin1", "replace")) - 1
    def add(self, table, *records):
        self.t[table] += [list(x) for x in records]
        return len(self.t[table]) - len(records)
    def extend(self, table, record, count_at, first_at, new):
        """Append to a record's list by moving the list to the end of its table."""
        old = self.t[table][record[first_at]:record[first_at] + record[count_at]]
        record[first_at] = self.add(table, *[list(x) for x in old], new); record[count_at] += 1

    # reading
    def conds(self, i):
        w = self.t[CHAT][i]
        return self.t[COND][w[10]:w[10] + w[9]]
    def events(self, table, first, n):
        for e in self.t[table][first:first + n]:
            args = self.t[4][e[0]][1]
            yield e[0], [x[0] for x in self.t[5][e[2]:e[2] + args]]
    def options(self, i):
        todo, seen = [i], set()
        while todo:
            x = todo.pop()
            if x in seen or x >= len(self.t[CHAT]): continue
            seen.add(x); w = self.t[CHAT][x]
            for k in range(w[3], w[3] + w[2]):
                yield k, self.t[OPT][k]
                if self.t[OPT][k][20] != NONE: todo.append(self.t[OPT][k][20])
    def opt_todos(self, op):
        return [a[0] for kind, a in self.events(3, op[16], op[15]) if kind == GIVE_TODO and a[0] in self.todo]
    def todo_acts(self, name, seen=None):
        """Everything finishing (or failing) a to-do changes, including to-dos it leads to."""
        seen = seen if seen is not None else set()
        if name in seen or name not in self.todo: return []
        seen.add(name); g = self.t[TODO][self.todo[name]]
        out = self.t[GOALS_ACT][g[4]:g[4] + g[3]] + self.t[FAIL_ACT][g[23]:g[23] + g[22]]
        for x in self.t[GOAL][g[17]:g[17] + g[16]]:
            out = out + self.t[GOALS_ACT][x[9]:x[9] + x[8]]
            for kind, a in self.events(1, x[19], x[18]):
                if kind == GIVE_TODO: out = out + self.todo_acts(a[0], seen)
        for table, n, first in ((1, g[13], g[14]), (2, g[32], g[33])):
            for kind, a in self.events(table, first, n):
                if kind == GIVE_TODO: out = out + self.todo_acts(a[0], seen)
        return out
    def opt_acts(self, op):
        out = self.t[OPT_ACT][op[6]:op[6] + op[5]]
        for name in self.opt_todos(op): out = out + self.todo_acts(name)
        return out

    def goal_keys(self, name, kind=SPEAK):
        g = self.t[TODO][self.todo[name]]
        return {self.t[15][x[4]][0] for x in self.t[GOAL][g[17]:g[17] + g[16]] if x[2] == kind}
    def closes(self, i):
        """The to-do goals that having talk i completes."""
        return {a[0] for _, op in self.options(i) for kind, a in self.events(3, op[16], op[15]) if kind == FINISH_GOAL}

    def index(self):
        self.sets = {}; self.who_sets = defaultdict(set); self.asks = defaultdict(set)
        self.values = defaultdict(lambda: {0}); self.counter = set()
        for i in [x for _, n, f, _ in self.t[GROUP] for x in range(f, f + n)] + [i for _, _, i in getattr(self, "openings", [])]: self.index_chat(i)
    def index_chat(self, i):
        got = defaultdict(set)  # a talk for another tutorial or membership sets nothing
        never = any(not signed(a) <= FLAGS[h] <= signed(b) for h, a, b in self.conds(i) if h in FLAGS)
        for _, op in self.options(i):
            for h, kind, v in self.opt_acts(op):
                if kind == 1:
                    got[h].add(signed(v))
                    if not never: self.values[h].add(signed(v))
                else: self.counter.add(h)
                self.who_sets[h].add(i)
        self.sets[i] = got
        for h, _, _ in self.conds(i): self.asks[h].add(i)

    def lower(self, h):
        """Whether only talks for Bronze or Silver members set h."""
        setters = [i for i in self.who_sets[h] if any(v > 0 for v in self.sets[i][h])]
        return bool(setters) and all(any(c[0] in (BRONZE, SILVER) and c[1] for c in self.conds(i)) for i in setters)

    # following a story
    def blocked(self, i, story, male):
        """The conditions of talk i, other than on the story itself, that can never hold."""
        bad = []
        for c in self.conds(i):
            h, a, b = c[0], signed(c[1]), signed(c[2])
            if h == story or h == LEVEL: continue
            if h == DATE: ok = b >= NOW
            elif h == MALE: ok = a <= male <= b
            elif h in FLAGS: ok = a <= FLAGS[h] <= b
            elif a <= 0 or b >= 9999 or h in self.counter or h in self.engine: ok = True  # wide ranges are the game's own tallies
            else: ok = any(a <= v <= b for v in self.values[h])
            if not ok: bad.append(c)
        return bad
    def asks_for(self, i, story):
        return [(signed(a), signed(b)) for h, a, b in self.conds(i) if h == story]
    def reach(self, story, male):
        got = {0}; chats = [i for i in self.who_sets[story] if not self.blocked(i, story, male)]
        while True:
            new = set(got)
            for i in chats:
                if all(any(a <= v <= b for v in got) for a, b in self.asks_for(i, story)): new |= self.sets[i][story]
            if new == got: return got
            got = new
    def missing(self, story, male, got):
        """Steps that talks wait for and the story never arrives at."""
        out = set()
        for i in self.asks[story]:
            if any(c[0] in (DATE, MALE) for c in self.blocked(i, story, male)): continue
            for a, b in self.asks_for(i, story):
                if a >= 1 and not any(a <= v <= b for v in got): out.add(a)
        return out

# Values that job, scene and shop files mention, so something other than a talk may set them.
OTHER_FILES = {
    0x0664953F, 0x0A85CF4D, 0x0A85CF4E, 0x0A85CF4F, 0x0B4075D8, 0x148E80EB, 0x149891CA, 0x150922F9, 0x150922FA,
    0x150922FB, 0x157D665B, 0x19254218, 0x1A8BA5A5, 0x1E5B269B, 0x207DB633, 0x207DB634, 0x26F88571, 0x2FFCC1EA,
    0x2FFCC1EB, 0x3690EAD7, 0x36950CE2, 0x38317C70, 0x384FBBED, 0x389D08B5, 0x39DD1D4E, 0x39DD1D4F, 0x39DD1D50,
    0x39DD1D51, 0x39DD1D52, 0x39DD1D53, 0x3F311F10, 0x3F3F5426, 0x41FEA2C5, 0x432E1203, 0x46FAE089, 0x492C2F2D,
    0x49CFCC89, 0x4AA22916, 0x4D4E44FC, 0x4F247250, 0x4FA426B3, 0x505E69FC, 0x50A06B74, 0x52C2A6F0, 0x52C2A6F1,
    0x52C2A6F2, 0x539D3C3F, 0x57C12474, 0x5E94C377, 0x6452E959, 0x657192D5, 0x65F77DEF, 0x66AB44B1, 0x6F1DC20F,
    0x72058442, 0x72CE8A4D, 0x759B9E44, 0x7B9A1898, 0x7F9E2260, 0x81406D14, 0x81BFA611, 0x83162403, 0x833AC300,
    0x845806CD, 0x86513A65, 0x87AC2A86, 0x8CC6A398, 0x8DBEE4FA, 0x8FC5DB84, 0x8FC5DB85, 0x93165D45, 0x93165D46,
    0x93165D47, 0x969F6DE0, 0x97CD880B, 0x97CD880C, 0xA4D5C75B, 0xA543B4AB, 0xA543B4AC, 0xA543B4AD, 0xA682CB92,
    0xA96EC71A, 0xA9B77EE3, 0xA9B77EE4, 0xAD1979B6, 0xAD560667, 0xB1F6279F, 0xB46692DB, 0xB7447D31, 0xB8F68DB9,
    0xB8F68DBA, 0xB8F68DBB, 0xB8F68DBC, 0xB8F68DBD, 0xB8F68DBE, 0xB8F68DBF, 0xB9073A60, 0xBB892B31, 0xBDB3A7D8,
    0xC023A14C, 0xC023A14D, 0xC42097B4, 0xC49325D7, 0xC6C249DE, 0xCA1F17A3, 0xCAC44140, 0xCC5337BA, 0xD156C8FD,
    0xD2D8E90A, 0xD73B703D, 0xDB27B5B2, 0xDC710B3B, 0xDD07141D, 0xDF9BBB39, 0xDFE69758, 0xE3A95D45, 0xE3C58681,
    0xE3C58682, 0xE71EA9EF, 0xE76C8A6F, 0xE98307AA, 0xEAE77B84, 0xEF2F98B3, 0xF1A0321C, 0xF8015A3E, 0xF8015A3F,
    0xFC8A25CE, 0xFC8A25CF, 0xFF8CEEDB}

# Switches only the server ever turned on: one for each of the five Stories, Simon's work offers, the
# reality show specials and Maria's follow-up to the first date.
SWITCHES = {0x479B6253, 0x6CAB6B66, 0xBD2A8358, 0x4F22860C, 0x2A4592F0, 0x1D1A567D, 0xEA668132, 0x804349AF}
# Talks are sorted by name, and story names start with the level they belong to.
LEVELS = [(1, 10), (347, 11), (767, 12), (1873, 13), (2141, 14), (2351, 15), (2840, 16), (3232, 17), (3502, 18),
          (3934, 19), (4299, 20), (4938, 21), (5313, 22), (5795, 23), (6035, 24), (6518, 25), (6943, 26), (7029, 27),
          (7207, 5), (7219, 6), (7303, 7), (8225, 8), (8758, 9), (9089, None)]
# The five stories of the "Stories" menu (Modern Guide to Love, Cape Town Confessions, Real Stars, The Return of
# The Count, Vital Signs). They play in a mode of their own, and that menu turns on each chapter's switch itself.
SERIES = range(9035, 10499)
CHAPTERS = {djb2("cm_%s_ep%d_unlocked" % (show, n)) for show, last in (("love", 4), ("cape_town", 2), ("real_stars", 5),
            ("count", 5), ("vital_signs", 6)) for n in range(1, last + 1)}
def named(table):
    """Look a table up by hash. A key of eight hex digits is the hash itself, where the name is not known."""
    return {int(k, 16) if re.fullmatch("[0-9a-f]{8}", k) else djb2(k): v for k, v in table.items()}

NAMES = named({"k_manager": "Simon", "k_publicist": "Maria", "k_cassio": "Cassio", "rival": "your rival",
         "k_rival_pc_female": "your rival", "k_rival_pc_male": "your rival", "k_starnewsray": "Ray Powers",
         "k_photographer": "the photographer", "k_photographer_2": "the photographer", "k_photographer_3": "the photographer",
         "k_paparazzi": "the paparazzo", "reality_camera": "the cameraman", "k_designer": "Misty",
         "k_maximilian_alucard": "Maximilian Alucard", "spouse": "%spouse_firstname%", "002caa47": "Gunner Peters", "12a75842": "Rafael", "k_head_nurse": "the head nurse", "197988d5": "%rival2_firstname%",
         "c57013be": "Alvin Greene", "1e87a461": "Maestro Sly", "f4ad244e": "Mari Han", "cd0ef394": "Liza Love",
         "c370f167": "your rival's manager", "095b50da": "Derek Forbes", "cba4533f": "Peter Conway", "7d159dc7": "Karl Lagerfeld",
         "4900678b": "Jen Atkin", "130148d3": "Jonathan", "130148d4": "Jonathan", "729050d2": "Mario", "37cb1cf1": "Kelly Anne",
         "10a7e743": "Mavis", "2f9ea533": "Grace Worthington", "6aeddb81": "Alonso Garcia", "5bebe42b": "Ethan Fox",
         "c1631ce1": "Will", "a347712e": "Nemo", "71cbf8b9": "Samantha", "5305f021": "Sabine Lavalle", "c719b2e9": "Dominika",
         "6ebab10b": "Hugh Tenpenny", "231041ea": "Jenny", "c03b2ede": "Evalyn Masters", "0627370c": "Estelle Mortimer",
         "5424afb1": "Miya Hotaru", "6990cf7f": "Prince James", "ff8815a9": "Tanya", "ca58ab9f": "Leo Dawkins",
         "0c17ff86": "Taylor Lancaster", "723d01aa": "Max Hunter", "0869e34d": "Jane", "752d73bc": "Sir Malcolm Addison",
         "222cf60f": "the perfumery manager", "2a587dfc": "the director", "3426c92c": "Victor Milner", "b6028213": "Olivia Hastings",
         "bbb3556f": "Michelle", "e30214fe": "Mitchell", "55946db0": "Steph", "08223d41": "Steven", "02985c96": "Tony", "02985d1a": "Tory"})
NAMES.update({djb2("%s_style%02d" % (k, n)): k.title() for n in range(1, 60)
              for k in ("kim", "khloe", "kris", "kendall", "kylie", "kourtney")})
HERS = {"Simon": "his", "Maria": "her", "Kim": "her", "Kourtney": "her", "Penny Lane": "her", "Sir Malcolm Addison": "his"}

PLACES = named({"downtown": " in Downtown LA", "hollywood": " in Hollywood", "beverly_hills": " in Beverly Hills",
          "bel_air": " in Bel Air", "miami": " in Miami", "airport": " at the airport", "seoul": " in Seoul",
          "soho": " in SoHo, New York", "st_moritz_ski_resort": " at the ski resort in St. Moritz",
          "belair_glamroom": " in the glam room of your Bel Air estate", "belair_grotto": " in the grotto of your Bel Air estate",
          "belair_design_studio": " in the design studio of your Bel Air estate", "prague_bar": " at the bar in Prague",
          "prague_bar_demo": " at the bar in Prague", "monaco_casino": " at the casino in Monaco",
          "iceland_club": " at the club in Reykjavik", "punta_mita": " in Punta Mita, Mexico",
          "venice_gallery": " at the gallery in Venice", "brooklyn_salon": " at the salon in Brooklyn",
          "adoption_center": " at the Love and Hope Adoption Center", "panino": " at Panino in Beverly Hills",
          "8591db4a": " at Panino in Beverly Hills", "tulip": " at Club Tulip in London", "2520fd93": " at Club Tulip in London",
          "oak": " at Oak in SoHo, New York", "7698d640": " at Oak in SoHo, New York", "donatellas": " at Donatella's in Milan",
          "97ed3ccc": " at Donatella's in Milan", "b16e30f1": " at The Brew Palms in Hollywood",
          "47c0d51a": " at Kim's mansion in Beverly Hills", "62f2f936": " in Simon's office in Hollywood",
          "6c4b7f1a": " in Maria's office at the CTM building in Hollywood", "9106013a": " at Kourtney's home in The Hamptons",
          "38a8f5e1": " in Sir Malcolm Addison's office in London", "26d586c0": " in his office in Miami",
          "25a6df88": " in his office near LAX", "07cbd3f3": " in his office near LAX", "15b48bb3": " at the Singh Industries office near LAX",
          "dc30cd5b": " at the Monstrobull Center near LAX",
          "5bf1728f": " at the NetHits office near LAX", "3413f815": " at PopGlam in Downtown LA", "e238ed2f": " at PopGlam in Downtown LA",
          "00b28c79": " at Mirimount Pictures in Hollywood", "791507a7": " at Mirimount Pictures in Hollywood",
          "60a6bbfd": " at Mirimount Pictures in Hollywood", "60ca2a7d": " at Mirimount Pictures in Hollywood",
          "a306e213": " at Mirimount Pictures in Hollywood", "c12c1b01": " at Mirimount Pictures in Hollywood",
          "f6f327aa": " at Mirimount Pictures in Hollywood", "1e117ae4": " at Metropolitan Magazine in Beverly Hills",
          "7a4645fd": " at Metropolitan Magazine in Beverly Hills", "04f67474": " at GLAMM Magazine in Las Vegas",
          "a7640d53": " at Muse in SoHo, New York", "0f4f1843": " at Muse in SoHo, New York", "25a5c4de": " at Muse in SoHo, New York",
          "805d80be": " at The Swan in The Hamptons", "59f80604": " at The Miraggio Grande in Las Vegas",
          "0e880844": " at The Miraggio Grande in Las Vegas", "2eaf6591": " at LAX", "710681e1": " at Britannia in London",
          "29f1182f": " at Britannia in London", "a49414fd": " at Britannia in London", "2b4765a1": " at Femme in Paris",
          "a4d67853": " at Femme in Paris", "3a40f76b": " at Femme in Paris", "202a4b0f": " at Femme in Paris",
          "4a25d69c": " at Alejandro's in Havana", "2168f0dc": " at Alejandro's in Havana", "8976b9f3": " in Penny Lane's office",
          "293482d2": " at Asadaux in Dubai", "1f7f4242": " at Sullivan's in Dublin", "bc41cb5b": " at Theia in Mykonos",
          "e4eeb5a2": " at Revolution Sushi Bar in Toronto", "9090c448": " at PopGlam in Santa Monica", "2a2efa42": " at Tendenza in Rome",
          "26a69763": " at Tajni in St. Barts", "66305599": " at Epik in Abu Dhabi", "f33ab868": " at the V.I.P. Club in Brooklyn",
          "e5ce4bfe": " at the Monstrobull Center near LAX", "57149f5f": " at Chateau Nuit in Las Vegas"})

# The job behind each story's first scene: its key, its name if the game shows one, where it is and whether it is an
# event or a job. Finishing it brings the story to step 2 (or the step given; the last number is the step before).
GIGS = named({
    "8_married_rabbits": (0x9973065C, "The Rabbit Party", "The Black Rabbit in Sydney", "event"),
    "9_loreal": (0x9355F77A, "#fierceandflawless Ad", "Metropolitan Magazine in Beverly Hills", "job"),
    "10_cavalli": (0x4071C7F7, "10AX Banker's Ball", "The 10AX in Florence", "event"),
    "10_vip_quest": (0x4577C38C, "XXV's Event", "The 10AX in Florence", "event"),
    "11_meet_anna": (0x7344E39A, "Femme Fashion", "Femme in Paris", "job"),
    "11_fashionmorality": (0x6B280955, "Conrad's Party", "Chateau Nuit in Las Vegas", "event"),
    "11_starhomes": (0x1CE07FD8, "Star Home Designs", "Mirimount Pictures in Hollywood", "job"),
    "12_dream_home_sanctuary": (0xCD4F8B6E, "Wild Lives Feature", "PopGlam in Cape Town", "job"),
    "12_royal_wedding": (0xDB866685, "A Royal Friendship", "The Swan in The Hamptons", "event"),
    "13_sly_rival": (0x704B3D13, "", "Lif in Miami", "event"),
    "13_biancaback": (0x74ED5160, "A Royal Charity", "The Ganzerveldt in Tribeca", "event"),
    "14_tokyo": (0x6AC2987C, "The Tokyo Feature", "Metropolitan Magazine in Beverly Hills", "job"),
    "14_dnd": (0x796ADB95, "A Role Play Exercise", "The Swan in The Hamptons", "event"),
    "14_spy": (0x94E2F7FB, "Smilebrite Banquet", "Britannia in London", "event"),
    "14_business_model": (0x495ADDC2, "Sunny Santa Monica", "PopGlam in Santa Monica", "job"),
    "14_harajuku": (0x4B0095BA, "The Kenji Connection", "The 10AX in Florence", "event"),
    "15_dnd2": (0x8BC2EF48, "Gabriel's Game Event", "The Swan in The Hamptons", "event"),
    "4e791764": (0x3859884E, "Homecoming Hang-out", "Mirimount Pictures in Hollywood", "job"),
    "15_global_tour": (0x57D2BEA8, "Guest Appearance on RPS", "Mirimount Pictures in Hollywood", "job"),
    "15_clubsurprise": (0x6E556BF4, "", "Chateau Nuit in Las Vegas", "event"),
    "e8ed22ea": (0x53B3C735, "Ballistae", "Mirimount Pictures in Hollywood", "job"),
    "16_starstyle_fitness": (0xC4C6C166, "La Scultura Event", "Tendenza in Rome", "job"),
    "16_dnd3": (0x4F902EAA, "Spellcantor III Event", "The Swan in The Hamptons", "event"),
    "16_rtbd": (0x60D0558D, "The Axala Event", "The Miraggio Grande in Las Vegas", "event"),
    "16_celebrities_got_talent": (0x0943C92D, "Nuit Live", "Chateau Nuit in Las Vegas", "event"),
    "16_cvr": (0xC3093508, "C v R Classy Styles", "Britannia in London", "job"),
    "16_rwp": (0xE518043A, "Clubbing with Rani", "Club Tulip in London", "event"),
    "16_rich_jimmy": (0x203FCEAC, "The Jimmy Jones Party", "The Miraggio Grande in Las Vegas", "event"),
    "16_flossy": (0xF8FDC901, "A Flossy Night Out", "Chateau Nuit in Las Vegas", "event"),
    "16_milan": (0x67515812, "The Hotellers Event", "Chateau Nuit in Las Vegas", "event"),
    "16_ultra_elite_gear": (0x45A7D271, "Virtuoso Billboard Ad", "PopGlam in Reykjavik", "job"),
    "17_chile": (0x36D304E7, "Chillin' in Chile", "Casa De Vidrio in Chile", "event"),
    "17_royal": (0xCBB63403, "The Royals' Ball", "Britannia in London", "event"),
    "17_sfa": (0x08FB497C, "Alejandro's Birthday", "Alejandro's in Havana", "event", 7),
    "17_hack_attack": (0x79484370, "Italia Con", "The 10AX in Florence", "event"),
    "18_outrageous": (0x9A739331, "OutRAGEous Event", "Chateau Nuit in Las Vegas", "event", 3),
    "19f999c4": (0x0857E07A, "Hotness Project", "Oak in SoHo, New York", "event", 5),
    "18_new_rival": (0x9D71B669, "An Eleganza Showcase", "Eleganza in Milan", "job"),
    "18_believer": (0xAEC34971, "", "The Atlantic in New Jersey", "event"),
    "18_new_salt": (0xB63A01F1, "The Hot Badge Ads", "PopGlam in Downtown LA", "job"),
    "18_mix_master": (0xD731A9ED, "Mach 5 Event", "The Black Rabbit in Sydney", "event", 3),
    "18_the_drop": (0xCDD07AC9, "Club Epik Event", "Epik in Abu Dhabi", "event"),
    "18_pranked": (0x67ED2108, "", "The Brew Palms in Hollywood", "event"),
    "18_bollylove": (0xAC1C6902, "The Bollylove Ads", "Metropolitan Magazine in Beverly Hills", "job"),
    "19_directorial_debut": (0x7BBA0B00, "The McGuffin", "Mirimount Pictures in Hollywood", "job"),
    "19_jpop": (0x655D831D, "Tsunami Aid Event", "Lavish in Tokyo", "event"),
    "19_vail": (0xF3EB9930, "A Vail V.I.P. Party", "the ski resort in Vail, Colorado", "event"),
    "19_videostar": (0xA4B036DB, "Plastica's record launch", "Lif in Miami", "event"),
    "19_futurist_fashion": (0x7FE194BD, "The Techa Party", "Lif in Miami", "event"),
    "19_last_fantasy": (0xD8F2C04D, "Lavish Gamers Event", "Lavish in Tokyo", "event"),
    "19_ardor": (0x5F5C4CE8, "Blanco's Celebration", "Donatella's in Milan", "event"),
    "19_seoul": (0x70FB9AEC, "Kim in K-World Event", "the K-World Stage in Seoul", "event"),
    "19_house_party": (0x87DDE8A8, "VIP Night at Nuit", "Chateau Nuit in Las Vegas", "event", 3),
    "20_extra_mile": (0xBF69B275, "", "El Canario in Punta Mita", "event"),
    "20_blindside": (0x221BD089, "Korkov's Throwback Show", "Muse in SoHo, New York", "job"),
    "20_triphoptour": (0xDAD3E52C, "Lif's Music Mixer", "Lif in Miami", "event"),
    "7c4ff36e": (0x299F76D4, "Zebra Publishing's event", "Oak in SoHo, New York", "event"),
    "20_king": (0x26633BA5, "Sly's Sydney Concert", "The Black Rabbit in Sydney", "event"),
    "20_flipside": (0x9BDCF70C, "Tulipfest", "Club Tulip in London", "event"),
    "20_novia_rising": (0x99D48D44, "The LeoTech Launch", "Tavrn in Malibu", "event"),
    "20_classico": (0xB140C22D, "A Classico Party", "The 10AX in Florence", "event"),
    "20_kanceled": (0xF70054F3, "The Blue Mist Party", "the Blue Mist Spa in Reykjavik", "event"),
    "ff3268c9": (0x9FA876D1, "Jared's Camera Test", "Mirimount Pictures in Hollywood", "job"),
    "0b778fe0": (0xED6D6392, "The Lip Off Press Event", "Lavish in Tokyo", "event"),
    "21_konspiracy": (0xF2C94E58, "Konspiracy Talk", "Mirimount Pictures in Hollywood", "job"),
    "21_soapy": (0xC3ECA149, "Julio's Mixer", "The Brew Palms in Hollywood", "event"),
    "21_kingthreads": (0xE7C01B71, "The Game Plan", "the Monstrobull Center near LAX", "event"),
    "21_global_fashion": (0x8F5A375C, "", "PopGlam's mountain set in Montana", "job"),
    "9e0f8f0f": (0xE7D68D05, "Lif Nation Event", "Lif in Miami", "event", 3, 2),
    "21_classio": (0x443DD3F1, "Sly Fit Commercial", "Mirimount Pictures in Hollywood", "job"),
    "22_novia_finale": (0x04C2DBA9, "The Novia World Event", "The Miraggio Grande in Las Vegas", "event"),
    "22_banger": (0x17E701AD, "A Star Light Mixer", "The Black Rabbit in Sydney", "event"),
    "22_phone_wars": (0xB7B23694, "GX6 Media Event", "Lif in Miami", "event"),
    "22_models_vs_models": (0xF14A50A5, "Wrecked Couture Shoot", "GLAMM Magazine in Las Vegas", "job", 3),
    "22_shaky_camera_work": (0x0C0283E3, "On Location in Dublin", "Sullivan's in Dublin", "job"),
    "22_cheaters_fix": (0xF6EE4DE4, "Infinitum Event", "The 10AX in Florence", "event"),
    "22_fallsview": (0x3671FC6A, "The Fallsview Event", "Femme in Paris", "job"),
    "22_swingers": (0x8F979E08, "Tajni's Promo Pics", "Muse in SoHo, New York", "job"),
    "22_jonathanation": (0xDCB48313, "Jonathanation Ad Shoot", "Metropolitan Magazine in Beverly Hills", "job"),
    "22_backup_hiro": (0x1BE67A96, "Miyako Ultra Dry Launch", "Lavish in Tokyo", "event"),
    "22_kalendar": (0x6EFD95E0, "F.C. January Shoot", "PopGlam in Reykjavik", "job"),
    "23_model_posse": (0xC0F4EBCA, "Throwback Night", "The Atlantic in New Jersey", "event"),
    "23_sour_grapes": (0x524F483A, "Flying Tortoise Event", "Casa De Vidrio in Chile", "event"),
    "23_super": (0xDB8C0D6D, "The Mykonos Event", "Theia in Mykonos", "job"),
    "24_mewatch": (0xEEDFC29A, "meWatch Party", "Lif in Miami", "event"),
    "24_coco_yorbo": (0x4AF53C2E, "", "The Brew Palms in Hollywood", "event"),
    "24_luxury": (0x270E1159, "", "Die Königliche in Vienna", "event"),
    "24_toc3": (0x2BE681CE, "T.o.C. 3 Promo Shoot", "PopGlam in Downtown LA", "job"),
    "24_fake_romance": (0x7B606F1C, "Tuscan Nights", "Panino in Beverly Hills", "event"),
    "24_fanvote": (0x51FB99C3, "Translations", "JBN in Tokyo", "job"),
    "24_scorpius": (0x5E8FCBBF, "The Scorpius Ads", "Metropolitan Magazine in Beverly Hills", "job"),
    "25_water_wear": (0xB3E6D572, "The Italian Design Event", "Donatella's in Milan", "event"),
    "25_dork_cassio": (0x5807CCC9, "PF 1000 TV Spot", "Mirimount Pictures in Hollywood", "job"),
    "25_the_leak": (0xDD6A0B9E, "", "Tajni in St. Barts", "event"),
    "25_indie_darling_part_trois": (0x131CD041, "Cheap Drinks Night", "Chateau Nuit in Las Vegas", "event"),
    "25_toc5": (0x2D0B35BC, "Alvin's Secret Meeting", "Revolution Sushi Bar in Toronto", "event"),
    "25_popglam_awards": (0x34BA980C, "A Glammy Party", "Lif in Miami", "event"),
    "25_balmainia": (0x04CA12FE, "Ballin' Balmain Event", "Femme in Paris", "job"),
    "feb4fb13": (0x1DA1E449, "Carve II's Cast Party", "Sullivan's in Dublin", "event"),
    "26_the_carve_lll": (0xBA27E8BD, "The Carve III Ads", "Metropolitan Magazine in Beverly Hills", "job"),
    "27_photo": (0xA85769CD, "Party Party", "The Atlantic in New Jersey", "event"),
    "27_fashion_icons": (0xDE1839C6, "Aurora Fashion Party", "Lif in Miami", "event"),
    "27_keepcool": (0xAE194D0B, "The UK Showcase", "Britannia in London", "job"),
    "27_si_swimsuit_issue": (0xCE6D269C, "Sports Insider's Party", "Oak in SoHo, New York", "event"),
    "7_married_miraggio": (0xA925C9C3, "The Miraggio Mixer", "The Miraggio Grande in Las Vegas", "event"),
    "19_being_kim": (0xAE3A7DE9, "GLAMM Most Glam Party", "Chateau Nuit in Las Vegas", "event", 3, 2),
    "23_flash_fashion": (0xA41760B4, "Van Veer Premiere", "Oak in SoHo, New York", "event"),
    "23_star_jack": (0xE042F8BD, "Numbix Commercial", "Mirimount Pictures in Hollywood", "job"),
    "25_sco_part_two": (0x1D21591C, "Miles Murphy Show", "Femme in Paris", "job"),
    "15_bestmodel": (0x530C4D4A, "New Hot Model Show", "Britannia in London", "job"),
    "22_besties": (0x8CF3EF2D, "The Ganzerveldt Gala", "The Ganzerveldt in Tribeca", "event"),
    "51f2f4df": (0x746052AB, "Let Them Eat Flesh", "Femme in Paris", "job", 1, 0)})

# Stories that begin with someone else's phone call about something the player has not heard of. Simon mentions it
# first, and that call follows. The number is the level, where the story's own name does not give it.
LEADS = named({
    "6_first_event": (0, "I signed you up for the Rising Star competition! The more jobs you finish, the higher you climb. I'm keeping score."),
    "12_walkabout": (0, "You've earned a break, so I'm sending you to Australia! Start packing. I still have to tell Maria."),
    "13_dubai": (0, "I'm hearing whispers about a very big fashion award. If Ray Powers calls, pick up!"),
    "d0322a20": (0, "I booked you a gig with Lextroll! Maria hasn't heard yet, so maybe don't bring it up."),
    "8f1e10ea": (0, "Aanya would love to work with you! I'm sorting out the details of your first gig now, so stay by the phone."),
    "15_extreme_clubbing": (0, "The makers of Excess, the energy drink, want you at their parties all over the world! I'm looking at the schedule now."),
    "16_she_follows": (0, "There's a Charity Costume Club Party coming up, and I think you should go. I'll let Maria know."),
    "17_fashionweek": (0, "Paris is calling! Maria is getting you on a flight for fashion week, and I hear Kim will be in town too."),
    "20_soap": (0, "Conquistar has a job for you, and it's a good one. Maria knows the rest, so she'll be in touch."),
    "21_designer": (0, "Kris has a big idea for you. How would you like to design your own clothes? Kim can't wait to talk about it."),
    "22_the_family_gal": (0, "You got the part! You're The Model in The Model and The Monster. Your co-star asked for your number, so I passed it on."),
    "24_party_grandma": (0, "Maria's grandmother Lucia is in town, and she'd love to see you at work. I'm finding something nice and tame for you two."),
    "kimbot_qvar1": (7, "Kim is setting her friend Olivia up on a date, and she'd like you there too. She'll call when it's time."),
    "kimbot_qvar3": (7, "Kim is asking Alvin Greene to a party in Sydney, and I told her you're great company. Expect her call."),
    "kimbot_qvar8": (7, "Kim is throwing a party in Vegas, and your name is on the list! She'll tell you the rest."),
    "kimbot_qvar6": (9, "Kim is putting on an event for Muse, and she'd love your help. She'll call as soon as everything's ready.")})

# Stories that look back on another one, so they wait until it has got this far.
AFTER = named({
    # Kim is in the dining room of the Beverly Hills estate; Sandra Kirkland at the Ice Club, which has to be open.
    "68de13fb": [("8_dream_home", 10)], "d30a7775": [("14_player_club", 2)],
    "77f2e5f4": [("71c4285e", 1)], "295c7f60": [("77f2e5f4", 3)], "8_player_store": [("77f2e5f4", 3)],
    "8_married_rabbits": [("9473119c", 2)], "9_kardashing": [("8_dj", 8)], "10_unstoppable": [("9_kardashing", 14)],
    "10b10533": [("9_modeling_intro", 5)], "11_covershoot": [("10b10533", 4), ("8_player_store", 9)], "12_runwayruler": [("8_player_store", 6)],
    "095c0525": [("8_dream_home", 10)], "81f1a806": [("8_dream_home", 10)], "8_dream_home_spa": [("8_dream_home", 10)],
    "8_dream_home_play_room": [("8_dream_home", 10)], "9_design_your_own_collection": [("8_dream_home", 10)],
    "10_belair_kitchen": [("8_dream_home", 10)], "12_dream_home_patio": [("8_dream_home", 10)],
    "12_dream_home_sanctuary": [("8_dream_home", 10)], "20_dream_home_houseparty": [("8_dream_home", 10)],
    "13_charity2": [("12_charity", 4)], "15_dnd2": [("14_dnd", 3)], "16_dnd3": [("15_dnd2", 5)],
    "20_forreal3": [("16_forreal", 3)], "21_forreal4": [("20_forreal3", 17)], "23_toc2": [("23_toc", 7)],
    "24_toc3": [("23_toc2", 2)], "24_toc4": [("24_toc3", 4)], "25_toc5": [("24_toc4", 5)],
    "24_stalking_dead2": [("15_the_stalking_dead", 9)], "25_stalking_dead3": [("24_stalking_dead2", 5)],
    "18_indie_darling_part_deux": [("18_indie_darling", 12)], "25_indie_darling_part_trois": [("18_indie_darling_part_deux", 7)],
    "20_novia_rising": [("17_novia", 15)], "22_novia_finale": [("20_novia_rising", 9)], "26_the_carve_lll": [("25_the_carve", 9)],
    "25_sco_part_two": [("20_so_chic_online", 16)]})
# Stories started by these calls of their own, although other people are waiting at the same step.
RING = {0x77F2E5F4: 7219, 0x295C7F60: 7294}
# Kim's friends at Panino are six versions of one blind date. The player picks one.
DATES = [(0xF98EFE3C, "Michelle, the artsy one."), (0x20DDBDCB, "Mitchell, the artsy one."), (0x4B13019D, "Steph, the sporty one."),
         (0x4B130260, "Steven, the sporty one."), (0x9D6DA6E3, "Tony, I like the name."), (0x9D6DA767, "Tory, I like the name.")]
# Left closed: a developer's test, small talk for a party that is over, a telling-off for missing shows nobody
# mentioned, a mix-up with the reality show, the plain copy of Flash Fashion, and calls about a failed marriage or chats with Kim that never happened.
NEVER = djb2("offline_never")
LAST_DAY, OPEN_END = 1766718000, 2082776399  # a few stories ended on 26 December 2025; the game's own open ones run to 2036
# Doors that only appear once something is set, which the lost opening talk did: the call that sends the player there now does.
OPENS = named({"8_complainer": 0xE4703D69, "9_modeling_intro": 0x52E6D267, "11_commercial": 0xA031BBDE, "12_runwayruler": 0x335455B2,
               "13_player_bar_intro": 0x3741AD95, "15_trophies_intro": 0x230FA888, "16_fiercer_things": 0x562EDE9A,
               "20_singh_platinum": 0x9C2C9C27, "24_glam_cred": 0x2429477E})
CLOSED = {NEVER, 0xFE43446E, 0x26A3442A, 0x26A3442B, 0x26A3442C, 0x06CAE229, 0x84A12594, 0xF484603E, 0x4EF647B1, 0x4061F264, 0x43AF4E4C,
          djb2("8_married_rabbits_failed")} | {djb2("kimbot_qvar%d" % n) for n in (2, 4, 5, 7)}
# To-dos of the game's own that no talk completed: the goal they wait for, and the talks that now complete it.
ENDS = {
    0x6F1206C8: (7263,),  # Misty's Deal: Misty in her office
    0xADE0F2F9: (384, 386),  # Coldest Winters: people congratulate you on the commercial
    0x412BD250: (1084,),  # Send It Up: Sir Malcolm at Britannia
    0x946527DC: (1988, 1989, 1991, 1992, 1994, 1995),  # Causing a Stir!: a guest tastes your drink
    0x2D72BE9D: (2026, 2027, 2028, 2029),  # Ladies' Man: the store in San Diego
    0x2740B201: (2490,),  # Deja Vu: Kim asks how it went
    0x155460EE: (3164,),  # Raul Chat: Raul at the hotel
    0xFF685A74: (4134,),  # Sensitive Talk: Khloe at the launch
    0xA69145E0: (4408,),  # Chevier Toronto Tour: Sandra inside
    0x19422CBE: (5715, 5717, 5719),  # Kim's Edge Offer: Kim at home
    0x993DD64C: (6103, 6104, 6105, 6106),  # the ending of Khloe's book: the family in The Hamptons
    0x7FF5AC51: (6309,),  # Tying Loose Ends: Alvin at Oak
    0x580E45A2: (6747, 6748, 6749, 6750)}  # The PopGlam Awards: the last speech
# Two more send the player to somebody who is not there. Going to the place is enough.
VISITS = {0x0A8D0AA2: ("Go to Shinjuku Gyoen in Tokyo", 0x121E72CB), 0x6C75E834: ("", djb2("hollywood_brand_office_lounge"))}
# Jobs that were booked by a lost phone call later in a story: the story, the step before, during and after the job,
# the job as in GIGS, and what the player needs first (MARRIED: a spouse, who is in the scene).
MARRIED = [0x9473119C, 2, 2]
LOST_JOBS = [
    ("8_dream_home_ds", 1, 2, 3, 0x8C008B3D, "Summer Styles Debut", "Metropolitan Magazine in Beverly Hills", "job", [[0xE7CD638E, 3, 3]]),
    ("10_meet_olivier", 10, 11, 11, 0x574F5131, "Balmain Night", "Panino in Beverly Hills", "event", []),
    ("10_unstoppable", 9, 10, 11, 0xC8570688, "An Unstoppable Party", "Lif in Miami", "event", []),
    ("11_married_paris", 0, 1, 3, 0x5E4CE6A5, "Body Language", "Femme in Paris", "job", [MARRIED, [0xA3EA08A4, 9, 99999]]),
    ("12_casino_intro", 0, 1, 2, 0xE70D7B15, "PG Monaco's Cover Shoot", "PopGlam in Monaco", "job", []),
    ("12_casino_intro", 2, 3, 4, 0xDF373DD6, "Monaco Casino Night", "the casino in Monaco", "event", []),
    ("12_london_polite", 6, 7, 7, 0x985FEEC6, "The London Operatic Ball", "Britannia in London", "event", []),
    ("12_married_london", 0, 1, 2, 0x2737FB6A, "A Fairy Tale Ball", "Britannia in London", "event", [MARRIED]),
    ("12_married_london", 2, 3, 4, 0x7718DC91, "Fairy Tale Styles", "Femme in Paris", "job", [MARRIED]),
    ("13_cluboak", 0, 1, 2, 0x35E8501F, "The Oak's Finest Event", "Oak in SoHo, New York", "event", []),
    ("13_dubai", 6, 7, 8, 0xBA1C8336, "The Asadaux", "Asadaux in Dubai", "event", []),
    ("14_married_dubai", 0, 3, 4, 0x024E40AE, "Still Hot Feature", "GLAMM Magazine in Las Vegas", "job", [MARRIED]),
    ("15_game_show", 9, 10, 10, 0xE5286C2E, "Secret Jerk Gala", "Lavish in Tokyo", "event", []),
    ("15_soquiche", 3, 4, 4, 0xD0D478C1, "So Quiche Party", "The 10AX in Florence", "event", []),
    ("16_favor", 1, 3, 4, 0x7BC3EC01, "The Lif Forever Event", "Lif in Miami", "event", [[0xA4CDF59A, 1, 1]]),
    ("17_hack_attack", 8, 9, 9, 0xA250B1A5, "", "Donatella's in Milan", "event", []),
    ("17_newmodel", 4, 5, 5, 0xDF31871D, "So Chic Spring Line", "the beach in Punta Mita", "job", []),
    ("17_superliza", 16, 20, 21, 0x0EB7EF1A, "For The Love Of It", "Mirimount Pictures in Hollywood", "job", [[0x26E23B68, 1, 1]]),
    ("17_superliza", 19, 20, 21, 0x0EB7EF19, "For The Love Of It", "Raja Motion Pictures in New Delhi", "job", [[0xFBB86E59, 1, 1]]),
    ("18_alienatedtrilogy", 12, 13, 13, 0x2CF6E6B2, "The Ray Powers Show", "Mirimount Pictures in Hollywood", "job", []),
    ("18_believer", 6, 7, 7, 0x872C77C3, "San Juan Afterparty", "Tavrn in Malibu", "event", [[0xDEFB1BD3, 1, 1]]),
    ("18_believer", 6, 7, 7, 0xFEA42A98, "", "Eleganza in Milan", "job", [[0xB14C12B6, 1, 1]]),
    ("19_jpop", 4, 5, 5, 0xC7C082E0, "Risqué Music Video", "Mirimount Pictures in Hollywood", "job", [[0xEDD412A4, 1, 2]]),
    ("19_jpop", 6, 7, 7, 0x674FC9D1, "Risqué Music Video", "JBN in Tokyo", "job", [[0x9F0FCC15, 3, 3]]),
    ("19_romantico", 12, 14, 14, 0x407F57FF, "", "the beach in Punta Mita", "job", []),
    ("20_billionaire_love_triangle", 6, 7, 7, 0xCECFAF02, "Rabbit Stars Event", "The Black Rabbit in Sydney", "event", []),
    ("20_kamp", 4, 5, 5, 0x734A4529, "Kamp K Feature", "Metropolitan Magazine in Beverly Hills", "job", []),
    ("20_moondog", 9, 10, 10, 0x2CF6E6B2, "The Ray Powers Show", "Mirimount Pictures in Hollywood", "job", []),
    ("20_perez_fix", 10, 11, 11, 0x7F886D6E, "The Slick Truth Documentary", "Mirimount Pictures in Hollywood", "job", []),
    ("20_ultimate_chef", 8, 9, 9, 0xD04CEE8C, "Ultimate Chef", "JBN in Tokyo", "event", []),
    ("21_classio", 9, 10, 10, 0xA2D8FB0C, "Classio Celebration", "The 10AX in Florence", "event", []),
    ("21_designer", 19, 20, 21, 0x7511D3E8, "Designer After Party", "Oak in SoHo, New York", "event", []),
    ("21_konspiracy", 6, 7, 7, 0x2E252166, "Forbes On Fashion", "Mirimount Pictures in Hollywood", "job", []),
    ("22_cheaters_fix", 9, 10, 10, 0xF6EE4DE7, "Abs Zero Event", "The Black Rabbit in Sydney", "event", [[0x2E04092A, 1, 1]]),
    ("22_cheaters_fix", 11, 12, 12, 0xF6EE4DEB, "Abs Zero Event", "The Black Rabbit in Sydney", "event", [[0xF7C47FF5, 1, 1]]),
    ("22_kingkarl", 1, 1, 2, 0xD8776810, "King of Seasons Event", "Eleganza in Milan", "job", [[djb2("offline_kingkarl_filmed"), 1, 1]]),
    ("22_kingkarl", 2, 3, 4, 0x11F871B1, "King of Seasons Party", "The 10AX in Florence", "event", []),
    ("22_models_vs_models", 18, 19, 19, 0x410B1594, "Sebastian Gautier Show", "Femme in Paris", "job", []),
    ("23_kris_kuisine", 9, 10, 10, 0x82E78781, "The Tokyo Cooking Show", "JBN in Tokyo", "event", []),
    ("24_fanvote", 8, 9, 9, 0x08032A27, "", "Panino in Beverly Hills", "event", []),
    ("24_stalking_dead2", 5, 6, 6, 0x184672DC, "Stalking Dead Party", "Lif in Miami", "event", []),
    ("25_lux_life", 7, 8, 8, 0xA952646D, "The Emperor Event", "The Miraggio Grande in Las Vegas", "event", [])]
PAUSE, PAUSE_LENGTH = djb2("offline_pause"), 900  # seconds between two of Simon's added calls
# Everyone has Gold, so all the members' calls would come at once from level 7. Here is the level each one waits for (women's and
# men's versions together). They ring after Simon's added calls, and only when the opening story (6_club10ax) is done.
MEMBERS = [(7, 19067, 19070), (8, 7999), (8, 7611), (9, 7384), (9, 8095), (9, 7646, 7660), (10, 193), (10, 7978), (10, 7669, 7678), (11, 348),
           (11, 7475), (11, 7690, 7704), (12, 452, 453), (12, 1116), (12, 7713, 7727), (13, 466), (13, 1937), (13, 7736), (14, 561), (14, 7455),
           (14, 7764), (15, 530), (15, 8215), (15, 7778, 7784), (16, 516), (16, 417), (16, 7791, 7805), (17, 7537), (17, 7814), (18, 576),
           (18, 603, 604), (18, 7830, 7844), (19, 7555), (19, 7853, 7854, 7868, 7869), (20, 590), (20, 644), (20, 7890), (21, 709), (22, 8035),
           (23, 778), (24, 7504), (25, 7522), (26, 7372)]
VIP_MONTH, VIP_BUSY, DAY = 0xC5222989, djb2("offline_vip_busy"), 86400  # the game made members wait 30 days after each story
SEASON_BUSY = djb2("offline_season_busy")  # one ended event at a time as well
YEARS = range(2026, 2036)  # in which holidays bring their own calls
JOB_LENGTH = 28800
HELLO = ["%player_name%, it's Simon! ", "Hey %player_name%, Simon here. ", "%player_name%! Got a minute? ", "Hi %player_name%, it's Simon. "]
REPLY = ["I'm on it!", "Sounds great!", "I'll be there!", "Thanks, Simon!", "On my way!"]

class Repair(Quests):
    def __init__(self, data):
        super().__init__(data)
        self.engine = ENGINE | CHAPTERS
        self.done, self.openings, self.queue, self.skip, self.switched, self.opened = [], [], [], {}, set(), set()
        for c in self.t[COND]:
            if c[0] in SWITCHES and c[1] == 1: c[1] = 0
            if c[0] == DATE and c[2] == LAST_DAY: c[2] = OPEN_END
        self.learn_names(); self.index(); self.open_seasons(); self.corrections(); self.open_switches()

    def learn_names(self):
        """Work out what places and people are called from the game's own to-do lines."""
        place = re.compile(r"\b(?:at|in|inside|outside|on) (?:the |your |his |her |their )?[A-Z0-9][^.!?]*$")
        person = re.compile(r"(?:Speak|Talk|Chat) (?:to|with) ((?:[A-Z][\w'.\-]*\s?)+?)(?= (?:at|in|on|about|outside|inside|near|to|again|and|before)\b|$)")
        lines = defaultdict(set)
        for g in self.t[GOAL]:
            if g[2] == SPEAK: lines[self.t[15][g[4]][0]].add(self.s(g[0]))
        self.place, self.person = defaultdict(Counter), defaultdict(Counter); at = defaultdict(set)
        def clean(s):
            s = re.sub(r"\s*(?: - |\*|[-(]\s*(?:AVAI|Tip|Fly|LVL|Level|VIP)).*$", "", s).strip(" .!-")
            m = place.search(s); m = m and re.sub(r" (?:for|with|and|on|to) .*$", "", m.group(0))
            m = m and re.sub(r"^(?:in|on) .+ (?=(?:at|in) (?:the |your )?[A-Z])", "", m)
            return m and re.sub(r", (?:CA|CA\.|FL|ENG|FR|California)$", "", m).replace("Rekjavik", "Reykjavik")
        chats = [x for _, n, f, _ in self.t[GROUP] for x in range(f, f + n)]
        for i in chats:
            for c in self.conds(i):
                if c[1] == c[2]: at[(c[0], c[1])].add(self.t[CHAT][i][6])
        for i in chats:
            w = self.t[CHAT][i]
            for _, op in self.options(i):
                for kind, a in self.events(3, op[16], op[15]):
                    if kind == FINISH_GOAL:
                        for s in lines.get(a[0], ()):
                            if clean(s): self.place[w[6]][clean(s)] += 3
                            m = person.match(s)
                            if m: self.person[w[7]][m.group(1).strip()] += 1
                    elif kind == GIVE_TODO and a[0] in self.todo:
                        g = self.t[TODO][self.todo[a[0]]]
                        for h, _, v in self.t[OPT_ACT][op[6]:op[6] + op[5]]:
                            for where in at.get((h, v), ()):
                                for x in self.t[GOAL][g[17]:g[17] + g[16]]:
                                    if clean(self.s(x[0])): self.place[where][clean(self.s(x[0]))] += 1
    def where(self, loc):
        """The wording that belongs to this place more than to any other, or nothing if unsure."""
        if loc in PLACES: return PLACES[loc]
        if not hasattr(self, "wording"):
            self.wording = Counter()
            for seen in self.place.values(): self.wording.update(seen)
        best = sorted(((n * n / self.wording[p], n, p) for p, n in self.place[loc].items() if len(p) < 60), reverse=True)
        sure = [x for x in best if x[1] * 2 > self.wording[x[2]] and x[1] >= 2]
        best = sure or [x for x in best if x[1] * 5 >= self.wording[x[2]] and x[1] >= 4]  # one venue, several rooms
        if not best: return ""
        top = [p for score, n, p in best if score * 3 >= best[0][0]]  # prefer the fuller wording
        return " " + max(top, key=lambda p: ("," in p or " in " in p, -len(p)))
    def who(self, npc):
        if npc in NAMES: return NAMES[npc]
        best = self.person[npc].most_common(1)
        return best[0][0] if best else ""

    # changing
    def level(self, story):
        at = sorted(i for i in self.asks[story] if any(a >= 1 for a, _ in self.asks_for(i, story)))
        at = at[len(at) // 2] if at else 0
        return next((lv for (a, lv), (b, _) in zip(LEVELS, LEVELS[1:]) if a <= at < b), None)
    def open_switches(self):
        """Allow what waits for a switch that nothing in the game ever turns on: the server did that.

        Only switches that a quest depends on are opened, and only when every talk
        that looks at them wants them on; otherwise the game has its own version for "off"."""
        entries = [x for _, n, f, _ in self.t[GROUP] for x in range(f, f + n)]
        named = {a[0] for t in (5, 15) for a in self.t[t]}
        def dead(h):
            return (h not in named and h not in CLOSED and h not in OTHER_FILES and h not in self.engine and h not in FLAGS and h not in self.counter
                    and h not in (LEVEL, DATE, MALE) and not any(v > 0 for i in self.who_sets[h] for v in self.sets[i][h])
                    and all((c[1], c[2]) == (1, 1) for i in self.asks[h] for c in self.conds(i) if c[0] == h))
        waits = {}
        for i in entries:
            if i not in SERIES and (self.blocked(i, None, 0) or self.blocked(i, None, 1)):
                waits[i] = {c[0] for c in self.conds(i) if c[0] not in FLAGS and dead(c[0])}
        given = {name for i in entries if i not in waits for _, op in self.options(i) for name in self.opt_todos(op)}
        chosen = set()
        for i, switches in waits.items():
            if any(name not in given for _, op in self.options(i) for name in self.opt_todos(op)): chosen |= switches
        for h in sorted(chosen):
            for i in sorted(self.asks[h]):
                bad = [c for c in self.conds(i) if c[0] == h]
                self.without(i, bad)
                # a talk that nothing would stop from repeating is told once
                if not any(self.ends(i, c) for c in self.conds(i)):
                    once = djb2("offline_once_%d" % i); w = self.t[CHAT][i]
                    w[9], w[10] = w[9] + 1, self.add(COND, *[list(c) for c in self.conds(i)], [once, 0, 0])
                    for _, op in list(self.options(i)):
                        if op[20] == NONE: self.extend(OPT_ACT, op, 5, 6, [once, 1, 1])
            self.done.append((h, 1, "switch only the server could turn on")); self.switched.add(h)
        self.index()
    def ends(self, i, c):
        """Whether having talk i makes its own condition c false."""
        a, b = signed(c[1]), signed(c[2])
        return any(not a <= v <= b for v in self.sets[i].get(c[0], ())) or (c[0] in self.counter and i in self.who_sets[c[0]])
    def touch(self, chats):
        for i in chats: self.index_chat(i)
    def without(self, i, bad):
        w = self.t[CHAT][i]; keep = [list(c) for c in self.conds(i) if c not in bad]
        level = next((lv for (a, lv), (b, _) in zip(LEVELS, LEVELS[1:]) if a <= i < b), None)
        if level and not any(c[0] == LEVEL for c in keep): keep.insert(0, [LEVEL, level, 99999])  # still not too early
        w[9], w[10] = len(keep), self.add(COND, *keep) if keep else 0
    def step(self, story, v, male=None):
        """Talks that wait for exactly this step (or a range holding it) and can happen."""
        return [i for i in self.asks[story] if any(a <= v <= b and a >= 1 for a, b in self.asks_for(i, story))
                and (any(a == b == v for a, b in self.asks_for(i, story)) or all(b < 99 for _, b in self.asks_for(i, story)))]
    def make_todo(self, story, v):
        """A to-do "Speak to X at Y" for the people waiting at this step; None if they phone instead."""
        chats = [i for i in self.step(story, v) if not any(c[0] != MALE for c in self.blocked(i, story, 0))]
        people = [i for i in chats if self.t[CHAT][i][12] == 0]
        if not people or any(self.t[CHAT][i][12] and self.rings_now(i, story) for i in chats): return None
        main = [self.main_talk(story, people, sex) for sex in (0, 1)]; main = [i for i in main if i is not None]
        spots = {tuple(self.t[CHAT][i][6:8]) for i in main}; places = {loc for loc, _ in spots}
        names = {self.who(npc) for _, npc in spots}; wheres = {self.where(loc) for loc in places}
        who = names.pop() if len(names) == 1 else ""; where = wheres.pop() if len(wheres) == 1 else ""
        if not who and not where: return None
        live = {self.t[15][g[4]][0] for g in self.t[GOAL] if g[2] == SPEAK}
        chosen = [i for i in people if tuple(self.t[CHAT][i][6:8]) in spots]
        name = "offline_%08x_%d" % (story, v); keys = sorted(self.closes(main[0]) - live); key = keys[0] if keys else djb2(name + "_goal")
        said = {(tuple(self.t[CHAT][i][6:8]), self.s(self.t[CHAT][i][0])) for i in chosen}  # some talks are kept twice, for two branches
        chosen += [i for i, w in enumerate(self.t[CHAT][:self.entry]) 
                   if tuple(w[6:8]) in spots and i not in chosen and (tuple(w[6:8]), self.s(w[0])) in said]
        for i in chosen:
            for k, op in list(self.options(i)):
                have = [a[0] for kind, a in self.events(3, op[16], op[15]) if kind == FINISH_GOAL]
                if op[20] == NONE and key not in have: self.event(op, FINISH_GOAL, key)
        text = "Speak to " + who + self.whose(who, where) if who else "See who's waiting for you" + where
        self.closers[self.add_todo(name, ("Talk to " if who == "Simon" else "Meet ") + who if who else "A new face", text, SPEAK, key)] = set(chosen)
        return djb2(name), who, where
    def rings_now(self, i, story):
        """Whether call i waits for nothing else than the story, so that it comes before the player can go anywhere."""
        return all(h in FLAGS or h in (story, LEVEL, MALE) or h in self.engine or signed(a) <= 0 for h, a, b in self.conds(i))
    def main_talk(self, story, people, sex):
        """The talk that matters most among people waiting at the same step."""
        def weight(i): return bool(self.closes(i)), story in self.sets[i], sum(1 for _ in self.options(i))
        here = [i for i in people if not any(c[0] == MALE for c in self.blocked(i, story, sex))]
        return max(here, key=weight) if here else None
    @staticmethod
    def whose(who, where, caller=""):
        """"in Simon's office" is "in his office" for Simon, and "in my office" when he says it himself."""
        if caller and caller + "'s" in where: return where.replace(caller + "'s", "my")
        return where.replace(who + "'s", HERS[who]) if who in HERS else where
    def add_todo(self, name, title, text, kind, key, acts=()):
        goal = self.add(GOAL, [self.add_text(text), 0, kind, 0, self.add(15, [key])] + [0] * 16 + [NONE, 0])
        g = [0] * 38; g[0], g[1], g[6], g[16], g[17], g[19] = djb2(name), self.add_text(title), 2, 1, goal, NONE
        g[3], g[4] = len(acts), self.add(GOALS_ACT, *acts) if acts else 0
        self.todo[g[0]] = self.add(TODO, g)
        return g[0]
    def event(self, op, kind, *args):
        self.extend(3, op, 15, 16, [kind, 0, self.add(5, *[[x] for x in args]), 0, 0, 0, 0, 0])
    def give(self, op, name):
        if name not in self.opt_todos(op): self.event(op, GIVE_TODO, name)

    def needs(self, story, talks):
        """What another story must have reached before every one of these talks can happen."""
        shared = set.intersection(*[{tuple(c) for c in self.conds(i)} for i in talks]) if talks else set()
        inside = {i for i in self.asks[story] if any(a >= 1 for a, _ in self.asks_for(i, story))}
        known = {story, LEVEL, DATE, MALE} | FLAGS.keys() | CLOSED
        out = [list(c) for c in sorted(shared) if c[0] not in known and signed(c[1]) >= 1
               and not any(c in map(tuple, self.blocked(i, story, sex)) for i in talks for sex in (0, 1))
               and (c[0] in self.engine or self.who_sets[c[0]] - inside)]
        for name, a in AFTER.get(story, ()):
            h = int(name, 16) if re.fullmatch("[0-9a-f]{8}", name) else djb2(name)
            if h not in [c[0] for c in out]: out.append([h, a, 99999])
        return out

    def add_option(self, reply, acts, todo, job):
        op = list(self.t[OPT][self.model_opt]); self.add(OPT, op); op = self.t[OPT][-1]
        op[0], op[5], op[6], op[15], op[16], op[20] = self.add_text(reply), len(acts), self.add(OPT_ACT, *acts) if acts else 0, 0, 0, NONE
        if todo: self.give(op, todo)
        if job: self.event(op, START_JOB, job, JOB_LENGTH)
    def call(self, story, level, text, conds, options):
        """Add a phone call from Simon. Each option is (reply, what it sets, to-do it gives or None, job it books or None)."""
        k = len(self.t[OPT])
        for option in options: self.add_option(*option)
        w = list(self.t[CHAT][self.model_call]); w[0], w[2], w[3] = self.add_text(HELLO[len(self.openings) % len(HELLO)] + text), len(options), k
        conds = [[LEVEL, level, 99]] + conds; w[9], w[10] = len(conds), self.add(COND, *conds)
        i = self.add(CHAT, w); self.openings.append((level, story, i)); self.queue.append((level, min(self.asks[story]), i)); self.touch([i])
        return i
    model_call, model_opt = 8671, 31462

    def opening(self, story, v, extra):
        self.opened.add(story); talks = self.step(story, v); calls = [i for i in talks if self.t[CHAT][i][12]]; needs = self.needs(story, talks)
        level, text = LEADS.get(story, (0, "")); level = level or self.level(story); job = GIGS.get(story); n = len(self.openings)
        if story in RING: calls = [RING[story]]
        if calls and not job and not text and (len(calls) == len(talks) or story in RING):  # it starts with a phone call: let that ring
            for i in calls:
                w = self.t[CHAT][i]; keep = [list(c) for c in self.conds(i)]; keep += [c for c in needs if c not in keep]
                for c in keep:
                    if c[0] == story: c[1] = 0
                if not any(c[0] == LEVEL for c in keep): keep.insert(0, [LEVEL, level, 99])
                w[9], w[10] = len(keep), self.add(COND, *keep); self.queue += [(level, i, i)] * (story not in RING)
                for _, op in self.options(i):
                    if op[20] == NONE and story not in self.sets[i]: self.extend(OPT_ACT, op, 5, 6, [story, 1, v])
            self.touch(calls); return "its own first call now rings"
        acts = [[h, 1, x] for h, x in extra] + ([[OPENS[story], 1, 1]] if story in OPENS else [])
        if job:
            key, event, place, kind, *steps = job; finish, start = steps + [2, 1][len(steps):]
            started = djb2("offline_%08x_started" % story)  # so a save from before the jobs came back gets its job too
            if start: acts.append([story, 1, start])
            text, todo = self.book(story, start, finish, talks if v == start else [], event, " at " + place, kind, key)
            i = self.call(story, level, text, [[story, 0, start], [started, 0, 0]] + needs, [(REPLY[n % len(REPLY)], acts + [[started, 1, 1]], todo, key)])
            if finish != v: self.point(story, finish)
            return "new call that books the job"
        todo = None if text else self.make_todo(story, v)
        if todo:
            _, who, where = todo; Who = who[:1].upper() + who[1:]; there = self.whose(who, where, "Simon")
            if who == "Simon": text = ["Come see me%s. I have something for you.", "Can you meet me%s? Let's talk."][n % 2] % there
            elif who: text = [Who + " would like to talk to you%s.", Who + " is hoping to see you%s. Stop by when you can.",
                              "Do you have time for " + who + "? You're expected%s.", Who + " wants to meet you%s. Go say hello!"][n % 4] % there
            else: text = ["There's someone you should meet%s. Go say hello!", "Someone is waiting for you%s. Stop by when you can."][n % 2] % where
        self.call(story, level, text or "I'm lining up something new for you. I'll be in touch!", [[story, 0, 0]] + needs,
                  [(REPLY[n % len(REPLY)], [[story, 1, v]] + acts, todo and todo[0], None)])
        return "new call" + ("" if todo else " that announces the next one" if story in LEADS else " without a to-do")

    def book(self, story, start, finish, talks, event, where, kind, key):
        """Simon's words and the to-do for a job. Finishing it moves the story on."""
        n = len(self.openings); people = [i for i in talks if not self.t[CHAT][i][12] and not self.blocked(i, story, 0)]
        main = self.main_talk(story, people, 0); who = self.who(self.t[CHAT][main][7]) if main is not None else ""
        if kind == "event":
            text = (['You\'re on the guest list for "%s"%s.', '"%s" is happening%s, and they want you there.', 'I booked you an appearance at "%s"%s.'][n % 3]
                    % (event, where) if event else ["I booked you an appearance%s.", "They'd love you to make an appearance%s."][n % 2] % where)
            goal = 'Attend "%s"%s' % (event, where) if event else "Make an appearance" + where
        else:
            text = (['I have a new job for you: "%s"%s.', 'You got the job! It\'s "%s"%s.', 'They want you for "%s"%s. I already said yes!'][n % 3]
                    % (event, where) if event else "I booked you a photo shoot%s." % where)
            goal = 'Complete "%s"%s' % (event, where) if event else "Complete the photo shoot" + where
        if who:
            Who = who[:1].upper() + who[1:]
            text += " " + [Who + " will be there, so say hello!", "Look out for %s while you're there." % who, "You'll find %s there too." % who][n % 3]
            goal += " and say hello to " + who
        acts = [[story, 1, finish], [PAUSE, 1, 0]]; name = "offline_%08x_%d" % (story, start or finish)
        if djb2(name) in self.todo: name += "b"  # the same step on another branch
        return text, self.add_todo(name, event or ("Special Guest" if kind == "event" else "Picture Perfect"), goal, FINISH_JOB, key, acts)

    def point(self, story, m):
        """Hand out a to-do wherever a talk or a finished to-do now leads to step m."""
        todo = self.make_todo(story, m)
        if not todo: return
        people = self.closers[todo[0]]; spots = [self.t[CHAT][i][6:8] for i in people if not self.t[CHAT][i][12]]
        keys = set().union(*[self.closes(i) for i in people])
        for i in sorted(self.who_sets[story]):
            if m not in self.sets[i][story] or i in people or self.t[CHAT][i][6:8] in spots: continue  # nobody sends the player to themselves
            for _, op in list(self.options(i)):
                names = self.opt_todos(op)
                if any(self.goal_keys(name) & keys for name in names if name != todo[0]): continue  # the game's own to-do says so already
                if any(a[0] == story and a[2] == m for a in self.t[OPT_ACT][op[6]:op[6] + op[5]]): self.give(op, todo[0]); continue
                for name in names:
                    g = self.t[TODO][self.todo[name]]
                    if any(a[0] == story and a[2] == m for a in self.t[GOALS_ACT][g[4]:g[4] + g[3]]) and \
                            todo[0] not in [a[0] for _, a in self.events(1, g[14], g[13])]:
                        self.extend(1, g, 13, 14, [GIVE_TODO, 0, self.add(5, [todo[0]]), 0, 0, 0, 0, 0])

    def repair(self, story, last):
        """Fix one story. Returns False if it should be looked at again after its neighbours."""
        ignored = set()
        for _ in range(60):
            for male in (0, 1):
                got = self.reach(story, male); miss = self.missing(story, male, got) - ignored
                if miss: break
            else: return True
            m = min(miss); below = [v for v in got if v < m]; p = max(below)
            fits = lambda i: all(any(a <= v <= b for v in got) for a, b in self.asks_for(i, story))
            links = [(i, self.blocked(i, story, male)) for i in self.who_sets[story] if fits(i) and self.sets[i][story] - got]
            links = [(i, bad) for i, bad in links if bad]
            if p == 0 and links and all({c[0] for c in bad} & {DATE, BRONZE, SILVER} for _, bad in links):
                self.skip[story] = "ended event" if any(c[0] == DATE for _, bad in links for c in bad) else "lower membership"; return True
            links = [(i, bad) for i, bad in links if not any(c[0] in (DATE, MALE, BRONZE, SILVER) or c[0] in CLOSED or self.lower(c[0]) for c in bad)]
            if links:
                if not last and any(c[0] not in FLAGS for _, bad in links for c in bad): return False
                few = min(len(b) for _, b in links); pick = {tuple(map(tuple, b)) for _, b in links if len(b) == few}; pick = min(pick)
                for i, bad in links:
                    if tuple(map(tuple, bad)) == pick: self.without(i, bad)
                self.done.append((story, m, "dropped a requirement nobody can meet")); continue
            if p == 0:
                if story in self.opened: ignored.add(m); continue
                here = self.step(story, m)
                if here and all(any(self.lower(c[0]) for c in self.conds(i)) for i in here): self.skip[story] = "lower membership"; return True
                extra = []
                for sex in (0, 1):
                    bad = [(len(b), i, b) for i in here for b in [[c for c in self.blocked(i, story, sex) if c[0] != DATE]] if not any(c[0] == MALE for c in b)]
                    if bad and min(bad)[0]:
                        for c in min(bad)[2]:
                            if c[0] in FLAGS: self.without(min(bad)[1], [c])
                            else: extra.append((c[0], c[1])); self.values[c[0]].add(c[1])
                self.done.append((story, m, self.opening(story, m, sorted(set(extra))))); continue
            here = [i for i in self.step(story, p) if not self.blocked(i, story, male)]
            quiet = [i for i in here if not self.sets[i].get(story)]
            if not here:  # nothing happens at the step before, so arrive one step further on
                for i in list(self.who_sets[story]):
                    if p not in self.sets[i][story]: continue
                    for _, op in list(self.options(i)):
                        for a in self.t[OPT_ACT][op[6]:op[6] + op[5]]:
                            if a[0] == story and a[1] == 1 and a[2] == p: a[2] = m
                        for name in self.opt_todos(op):
                            for a in self.todo_acts(name):
                                if a[0] == story and a[1] == 1 and a[2] == p: a[2] = m
                self.index(); after = self.reach(story, male)
                if m not in after: ignored.add(m)
                else: self.point(story, m); self.done.append((story, m, "step %d now leads to %d" % (p, m)))
                continue
            chain = {(h, v) for i in quiet for h, vs in self.sets[i].items() for v in vs if v > 0}  # not in the middle of a conversation
            on = lambda i: any((h, v) in chain and v in self.sets[i].get(h, ()) for j in here if j != i and any(self.sets[j].values())
                               for h, a, b in self.conds(j) if signed(a) > 0 for v in range(signed(a), min(signed(b), signed(a) + 20) + 1))
            quiet = [i for i in quiet if not on(i)] or quiet
            if not quiet: ignored.add(m); continue  # the talks here already lead elsewhere: another branch
            main = max(quiet, key=lambda i: sum(1 for _ in self.options(i))); npc = self.t[CHAT][main][7]
            for i in quiet:
                if self.t[CHAT][i][7] != npc: continue
                for _, op in list(self.options(i)):
                    if op[20] != NONE: continue
                    names = self.opt_todos(op)
                    for name in names:
                        if not any(a[0] == story for a in self.todo_acts(name)):
                            self.extend(GOALS_ACT, self.t[TODO][self.todo[name]], 3, 4, [story, 1, m])
                    if not names: self.extend(OPT_ACT, op, 5, 6, [story, 1, m])
                self.touch([i])
            if m not in self.reach(story, male): ignored.add(m)
            else: self.point(story, m); self.done.append((story, m, "finishing step %d now leads to %d" % (p, m)))
        return True

    def change(self, i, h, *new):
        """Replace talk i's condition on h; with nothing new, just drop it."""
        w = self.t[CHAT][i]; keep = [list(c) for c in self.conds(i) if c[0] != h] + [list(c) for c in new]
        w[9], w[10] = len(keep), self.add(COND, *keep) if keep else 0
        self.touch([i])
    def shut(self, *talks):
        for i in talks: self.change(i, 0, [NEVER, 1, 1])
    def endings(self, *talks):
        return [op for i in talks for _, op in list(self.options(i)) if op[20] == NONE]
    def swap(self, i, old, new, kinds=(START_JOB, 8)):
        """Talk i starts job new instead of old."""
        for _, op in list(self.options(i)):
            for e in self.t[3][op[16]:op[16] + op[15]]:
                if e[0] in kinds and self.t[5][e[2]][0] == old: e[2] = self.add(5, [new], *self.t[5][e[2] + 1:e[2] + self.t[4][e[0]][1]])
    def corrections(self):
        """Single talks that would otherwise say something untrue, repeat for ever or never be heard."""
        self.closers = {}
        # The Rising Star competition waited for scores from the server. The player does well, with a while between calls.
        for calls, done, wait in (((7268, 7269, 7273), 0x4A320A79, "offline_rising"), ((7266, 7270, 7274), 0, "offline_rising_vip")):
            self.change(calls[0], done); self.change(calls[2], 0xE2BCA740)
            for i in calls[1:]: self.change(i, djb2(wait), [djb2(wait), 0, 0])
            for op in self.endings(*calls[:2]): self.event(op, TIMER, djb2(wait), 7200, 0)
        # Maria's advice to try Miami was kept for another version of the tutorial.
        self.change(7256, 0x7B43F3B8)
        # Simon's first special assignment came with a wait for the modelling agency's job, two levels later, so a new
        # player stood there at level 4 with no goals. The call without that wait now comes to everyone.
        self.change(19222, 0x7B43F3B8)
        # Tom Lord of the film agency asks for one more job and calls again, but only in another version of the tutorial.
        self.change(7277, 0x7B43F3B8)
        # Asking friends to join, with a code from the server.
        self.shut(18839)
        # Simon apologised to members for a long gone outage, with a gift of K-Stars. It now welcomes them.
        self.t[CHAT][8922][0] = self.add_text("Hi, %player_name%. It's Simon. Great news: you're a Gold VIP!||That's every VIP "
                                              "benefit there is, and you never have to pay for it.||I'm sending you a gift to celebrate!")
        # The hotel in Villa Jardin has no door until this is set, and a gym that waited for a sales talk that was lost.
        for op in self.endings(4891): self.extend(OPT_ACT, op, 5, 6, [0x74C39BD7, 1, 1])
        self.change(3207, 0xA0D31077)
        # These start one job while the to-do waits for another. Of the first three there is a second copy that is right.
        self.shut(2221, 3079, 3085)
        self.swap(5823, 0xF3F841DB, 0xC4A2D443); self.swap(7279, 0xA0B8D73E, 0x955AECEB)
        self.swap(18942, 0xA629893A, 0xB4E3DA16); self.swap(18942, 0xA629893F, 0xB4E3DA1B)
        self.swap(5633, 0x53350512, 0x8F2C7D39)
        for name, job in ((0x6D37CFFC, 0x8F2C7D39), (0x59AE4D4C, 0x9271A4ED), (0x8F77F6ED, 0x9271A4ED)):  # the last two: a shop under its old name
            for x in [x for g in self.t[TODO] if g[0] == name for x in self.t[GOAL][g[17]:g[17] + g[16]]]:
                if self.t[15][x[4]][0] in (0x53350512, 0x5B82D3B5): x[4] = self.add(15, [job])
        # Squads need the server. A sale at the shop left a to-do that nothing ends, next to the right one.
        self.shut(19045)
        for op in self.endings(8651):
            keep = [list(e) for e in self.t[3][op[16]:op[16] + op[15]] if not (e[0] == GIVE_TODO and self.t[5][e[2]][0] == 0xFE38ED21)]
            op[15], op[16] = len(keep), self.add(3, *keep)
        self.change(16776, LEVEL, [LEVEL, 8, 99])  # a party in Sydney, which opens at level 8
        # The program puts every player in one of two groups. These talks were only for the other one, with no copy for ours:
        # Maria's call about the 10AX opening, both her and Simon's words on the DJ contest, Ray Powers, Kris Jenner, the face.
        for i in (7243, 8278, 8280, *range(8232, 8236), 8558, 8064): self.change(i, 0x303DD588)
        # Marriage: the rival's jealousy needs a spouse, and Maria's pep talk about a broken marriage needs a broken one.
        self.change(8643, 0x84A12594, [0x9473119C, 0, 1]); self.change(8643, djb2("8_married_rabbits_failed"))
        # The honeymoon's dates lead to step 2 and its photo shoot to 6, but the calls after them waited for 4 and 7.
        honeymoon = djb2("6_married_honeymoon"); self.change(7289, honeymoon, [honeymoon, 2, 4]); self.change(17986, honeymoon, [honeymoon, 6, 99])
        # The reality show's crew waited for a mark nothing sets: the show is running from step 12. Members had a second
        # version of Simon's call with a mix-up in it.
        show, running = djb2("7_reality_project"), 0x2DBE3DB0
        for i in sorted(self.asks[running]):
            for c in self.conds(i):
                if c[0] == running: self.change(i, running, [show, 12, 99] if c[1] else [show, 0, 11])
            if self.t[CHAT][i][7] == djb2("reality_camera"):
                for op in self.endings(i): self.event(op, FINISH_GOAL, running)
        self.shut(8015, 8016)
        # Simon ending the Excess tour, which could ring before it began.
        self.shut(2480)
        # The gallery owner's guests are at the show in Florence during step 2, which nothing set.
        for op in self.endings(4976, 4977):
            if self.opt_todos(op): self.extend(OPT_ACT, op, 5, 6, [0x69A16C26, 1, 2])
        # Sandra's first words at the salon, the casino and in Toronto were lost, and she would not sell without them.
        self.change(197, 0x98654C49); self.change(848, 0xA3565D69); self.change(4408, 0x121263CA)
        # Misty stays in her office until the deal is done, and Miya's Hollywood video skipped a mark.
        self.change(7263, 0x6F6C101B, [0x6F6C101B, 2, 4])
        for i in (4125, 4126): self.change(i, 0xEDD412A4, [0xEDD412A4, 1, 2])
        # Thanksgiving calls at any time of the year, and Simon taking back the Karl Lagerfeld film just after offering it.
        self.shut(8049, 8050, 5568)
        # Simon's job from the biography story comes with his opening call; this one skipped to Maria's news of how it went.
        self.shut(4353)
        g = self.t[TODO][self.todo[0x0FF9DD4C]]; g[4], g[3] = self.add(GOALS_ACT, [djb2("offline_kingkarl_filmed"), 1, 1]), 1
        # Adopting: the nurse and the partner waited for a mark nothing sets. Kim's day at the centre comes first.
        babies, ready = djb2("9_babies"), 0xC98119E8
        for i in sorted(self.asks[ready]):
            for c in self.conds(i):
                if c[0] == ready: self.change(i, ready, [babies, 3, 99] if c[1] else [babies, 0, 2])
        for name, (text, place) in VISITS.items():
            goal = self.t[GOAL][self.t[TODO][self.todo[name]][17]]; goal[2], goal[4] = VISIT, self.add(15, [place])
            if text: goal[0] = self.add_text(text)
        # Two to-dos from an earlier version of this repair, which a save may still hold: a visit to Simon clears them.
        for old in ("offline_fe43446e_1", "offline_69a16c26_2"):
            self.add_todo(old, "Talk to Simon", "Go to Simon's office in Hollywood", VISIT, 0x62F2F936)
        # Some talks have a plain copy next to the members' one, and the game would pick either. The plain one often leads
        # nowhere for a member. Both copies of the fan club call (1926) are complete, and 8019 lost its members' copy above.
        copies = defaultdict(lambda: ([], []))
        for i in [x for _, n, f, _ in self.t[GROUP] for x in range(f, f + n) if x not in SERIES]:
            w = self.t[CHAT][i]; tier = [c for c in self.conds(i) if c[0] in (VIP, BRONZE, SILVER, GOLD)]
            if all(signed(a) <= FLAGS[h] <= signed(b) for h, a, b in tier):
                rest = frozenset(tuple(c) for c in self.conds(i) if c not in tier)
                copies[self.s(w[0]), w[6], w[7], rest][any(signed(c[1]) >= 1 for c in tier)].append(i)
        for plain, members in copies.values():
            if members: self.shut(*[i for i in plain if i not in (1926, 8019)])
        # A save may be on Flash Fashion's plain copy already. Its end now counts, for two later stories ask for it.
        for op in self.endings(*range(5838, 5853, 2)): self.extend(OPT_ACT, op, 5, 6, [djb2("23_flash_fashion"), 1, 6])
        # Ramesh's calls about trophies come after he has explained them.
        for i in range(2803, 2817): self.change(i, 0x7B549D88, [djb2("15_trophies_intro"), 6, 99]); self.queue.append((15, i, i))
        for w in self.t[CHAT]:  # Simon's tour of the Stories menu: the button has moved
            s = self.s(w[0])
            if "STORIES button in the top left of your screen" in s:
                w[0] = self.add_text(s.replace("in the top left of your screen", "in the toolbar at the bottom right of your screen"))
    def blind_date(self):
        """One call for all six dates, on three pages of names."""
        self.opened |= {story for story, _ in DATES}
        options = [(reply, [[story, 1, 1]], self.make_todo(story, 1)[0], None) for story, reply in DATES]
        none_yet = [[story, 0, 0] for story, _ in DATES] + [[0x71C4285E, 0, 0]]
        page = lambda text, part, conds: self.call(DATES[0][0], 6, text, conds, part)
        i = page("Kim wants to set you up on a blind date at Panino!||She gave me a few names. Who should I say yes to?",
                 options[:2] + [("Anyone else?", [], None, None)], none_yet)
        for text, part in (("Sure! There's also Steph, and then there's Steven.", options[2:4] + [("Anyone else?", [], None, None)]),
                           ("Last two: Tony and Tory.", options[4:])):  # three replies are all that fit on the screen
            w = [0] * 33; w[0], w[2], w[3], w[16] = self.add_text(text), len(part), len(self.t[OPT]), NONE
            for option in part: self.add_option(*option)
            last = self.t[OPT][self.t[CHAT][i][3] + 2]; i = last[20] = self.add(CHAT, w); self.touch([i])
    def lost_jobs(self):
        for name, before, during, after, key, event, place, kind, needs in LOST_JOBS:
            story, level = djb2(name), int(name.split("_")[0]); booked = djb2("offline_%08x_job_%d" % (story, during))
            last = during if needs or during == before + 1 else before  # the step between them is for a player who said no
            needs = needs + [[djb2(name + "_failed"), 0, 0]] * (MARRIED in needs)
            text, todo = self.book(story, during, after, self.step(story, during), event, " at " + place, kind, key)
            self.call(story, level, text, [[story, before, last], [booked, 0, 0]] + needs, 
                      [(REPLY[len(self.openings) % len(REPLY)], [[story, 1, during], [booked, 1, 1]], todo, key)])
            if after != during: self.point(story, after)
            self.done.append((story, during, "lost job booked again"))
    def goal_texts(self, name):
        g = self.t[TODO][self.todo[name]]
        return [g[1]] + [x[0] for x in self.t[GOAL][g[17]:g[17] + g[16]]]

    def run(self):
        self.blind_date(); self.lost_jobs()
        for last in (False, False, False, True, True):
            for story in sorted(self.asks, key=lambda h: (self.level(h) or 99, min(self.asks[h]))):
                if story in CLOSED or story in self.counter or story in FLAGS or story in (LEVEL, DATE, MALE): continue
                if (story in LEADS or max(self.values[story]) >= 2) and (self.level(story) or story in LEADS) and story not in self.skip:
                    self.repair(story, last)
        for key, talks in ENDS.items():
            for op in self.endings(*talks): self.event(op, FINISH_GOAL, key)
        self.line_up()
        for level, story, i in sorted(self.openings, key=lambda x: x[0]):
            self.t[GROUP].append([djb2("offline_%08x_call_%d" % (story, i)), 1, i, 0])
        self.same_room()
        while self.split_shared(): pass  # a to-do can hand out another one, so repeat until none differ
        self.dead_ends()
        self.lone_calls()
        return self

    def lone_calls(self):
        """The phone rings only for the first call of a group. Five calls came second in one, so they get their own."""
        for group in list(self.t[GROUP]):
            _, n, first, _ = group
            later = [i for i in range(first, first + n) if self.t[CHAT][i][12]][1:]
            if not later: continue
            if later != list(range(later[0], first + n)): raise SystemExit("a talk follows the second call in group %08x" % group[0])
            group[1] = later[0] - first
            for i in later: self.t[GROUP].append([djb2("offline_call_%d" % i), 1, i, 0])

    def added(self, story):
        """Simon's added call that opens a story."""
        found = [i for _, h, i in self.openings if h == story and any(c[0] == story and c[1] == 0 for c in self.conds(i))]
        if len(found) != 1: raise SystemExit("not one added call for %08x" % story)
        return found[0]
    def need(self, i, h, low, high): self.change(i, h, [h, low, high])
    def then(self, name, kind, arg):
        """Something more that happens when a to-do is done."""
        for g in [g for g in self.t[TODO] if g[0] == name]:
            self.extend(1, g, 13, 14, [kind, 0, self.add(5, [arg]), 0, 0, 0, 0, 0])
    def finish(self, key, *talks):
        for op in self.endings(*talks): self.event(op, FINISH_GOAL, key)

    def dead_ends(self):
        """Steps where a whole career, played through by a simulation of these talks, came to a halt. By level."""
        # 7: Cassio could only be met during the 10AX job.
        self.then(0x27FBE950, FINISH_GOAL, 0xC95F840D); self.finish(0xC95F840D, 7570)
        # 7: Victor Morcello could be met before the date that leads to him, which set the story back and left his to-do open.
        for i in (7965, 7966): self.need(i, 0xA3EA08A4, 3, 4)
        # 8: the photographer's call told the interview of "Talk of the Town" a second time, and each stopped the other.
        self.shut(self.added(0xE5D7AE46))
        # 10: D-Lish skipped ahead in the middle of a job, and the casino asked for a chat with the rival.
        self.need(283, 0x3F28C70C, 9, 9); self.change(283, 0x0B5B7BD9); self.change(84, 0xEEB484A8)
        for i in (13, 14): self.need(i, 0x42D642FF, 0, 1)
        # 11: only one of the three managers for So Chic ended the to-do.
        self.finish(0x5120B9F7, 9025, 9026)
        # 12: Korkov could be spoken to too early, which led to a step where nothing happens.
        self.shut(19090); self.finish(0xD1C1D18E, 19096, 19097)
        for i in (19096, 19097): self.need(i, 0x333D8F93, 17, 18)
        # 15: the secret jerk with exactly one clue, and the end of the perfume story for men.
        for h in (0xDF2A0E20, 0xDF2A0E21, 0xDF2A0E22): self.change(2491, h)
        self.t[CHAT][2491][14] = 0xFFFFFFFF
        for name in (0xFCCAE4DC, 0x9627807D):
            for a in self.todo_acts(name):
                if a[0] == 0x3D9F6629: a[2] = 9
            self.then(name, GIVE_TODO, 0x28F034EC)
        for i in range(2729, 2737): self.need(i, 0x3D9F6629, 8, 9)
        # 16: a tip-off missed at the hoteliers' event, and compliments of two kinds.
        self.need(3056, 0x5EAC998A, 0, 1); self.change(2909, 0x97E8A328, [0x3E3D9A9A, 0, 1])
        # 20: Maria's call told the biography story a second time. 22: so did one of the two about Crystal and Chad.
        self.shut(self.added(0x410DD254)); self.finish(0xCFD67562, 4368, 4343)
        self.need(self.added(0xD9D29C5D), 0x919720F7, 0, 0); self.need(5427, 0xD9D29C5D, 0, 0)
        self.change(5425, 0xFDC6D979, [0x64B554F6, 0, 0])
        # 23: Kim's other talks move the story on as well.
        self.finish(0xF2338B65, 5812, 5813, 5815, 5818, 5819, 5797, 5809, 5810)
        # 7 and 24: closing calls that waited for a chat during the job. 27: Simon's star gigs waited for themselves.
        self.change(7438, 0x9F249B2E, [0xFC77DDC1, 0, 0])
        for i in (6111, 6112): self.change(i, 0xB94666E9)
        for i in (7192, 7195, 7199): self.change(i, 0x727015F4)
        # The second and third star gigs rang only with no to-do open at all, and some to-do is nearly always open.
        for i in (7195, 7199): self.change(i, 0xA643067D)
        # Steps that wait for a value nothing in the game ever sets, with no other way on. In order: Pablo Frangera's watches,
        # Raul's call, the judges of the fashion awards, a closing word (its name is misspelt in the game), two bookings
        # by Simon, buying the amusement park, and the finished ski resort.
        for i, h in ((7971, 0x70A11588), (3160, 0xAC0B7678), (3264, 0x7F88C147), (3266, 0x7F88C147), (3268, 0x7F88C147),
                     (5004, 0x13DB843A), (2349, 0x22E351F8), (2838, 0x26EDE319), (4165, 0x58D0F4F8), (3389, 0x2C141B4B)):
            if h not in [c[0] for c in self.conds(i)]: raise SystemExit("talk %d has changed" % i)
            self.change(i, h)
        self.shut(3388)
        # The ended events. Three have an overall to-do that waited for a talk the server sent: their one job ends it now.
        for name, key in ((0x79F35A68, 0x72840BB1), (0xBCD38C7B, 0x5C4D4864), (0xB5535A61, 0x293FD11A)): self.then(name, FINISH_GOAL, key)
        # Zaddy Winter in Beverly Hills ticked off the meeting in Hollywood.
        for op in self.endings(13132):
            for a in self.t[OPT_ACT][op[6]:op[6] + op[5]]:
                if a[0] == 0xE281556A: a[0] = 0xC9EC78FE
        # Members have their own ending of the fifth anniversary's story, and the plain call gave a to-do it does not end.
        self.shut(8713); self.finish(0x43CD9183, 8719, 8721)
        # Miss Managed's outfit is one to-do or the other, whichever of her two talks came first. Another outfit was sold by
        # a pop-up shop that the server opened.
        for key in (0x7BB055B2, 0xF1BB1422): self.finish(key, 11152, 11153)
        self.shut(11954)
        # Halloween, a date for Willow's friend, Kris's party and the season of giving waited for an earlier event or a mark that
        # nothing sets.
        for i, h in ((17859, 0x2578C803), (19295, 0x9595C205), (17157, 0xA0DA1716), (12861, 0x02B51BF1), (12862, 0x02B51BF1)):
            if h not in [c[0] for c in self.conds(i)]: raise SystemExit("talk %d has changed" % i)
            self.change(i, h)
        # Kylie's birthday is planned once the party is over, also for those who did not speak to her there.
        for name in {n for op in self.endings(15808, 15813) for n in self.opt_todos(op)}: self.then(name, FINISH_GOAL, 0x499458C3)
        # Maria's evening at the theatre had no end for those who did not help either side.
        for i in (14696, 14697): self.change(i, 0x6963D8AF, [0x98E38330, 0, 0])
        # Czarina called again and again until the player had met her son.
        self.need(13226, 0x440E0372, 0, 0)
        # The Hollywood for Hope quiz never told the score.
        for i in range(6183, 6194): self.change(i, 0x3A9F125E)

    def same_room(self):
        """After some to-dos the game goes to a room afresh, so that its people get up and talk. Copies of them lack that
        step and the story stood still (two dinners with the Count): give it to those too."""
        rows = defaultdict(list)
        for g in self.t[TODO]: rows[g[0], tuple(tuple(a) for a in self.t[GOALS_ACT][g[4]:g[4] + g[3]])].append(g)
        for (name, acts), v in rows.items():
            go = {tuple(a) for g in v for kind, a in self.events(1, g[14], g[13]) if kind == GO}
            if not name or not acts or len(go) != 1: continue
            for g in v:
                if all(kind != GO for kind, _ in self.events(1, g[14], g[13])):
                    donor = next(d for d in v if any(k == GO for k, _ in self.events(1, d[14], d[13])))
                    step = next(e for e in self.t[1][donor[14]:donor[14] + donor[13]] if e[0] == GO)
                    self.report.append("%s: go to the room afterwards" % self.s(g[1]))
                    self.extend(1, g, 13, 14, list(step))

    def split_shared(self):
        """Some to-dos share one name, and the game takes the last of them, whoever gives it. Where they differ, a talk could
        end in another one's step (after the Count's dinner nothing followed). Each gets its own name here. The file lists
        them in the order of the talks that give them."""
        def content(k):
            g = self.t[TODO][k]; acts = lambda t, n, f: self.t[t][f:f + n]
            goals = [(self.s(x[0]), x[2], self.t[15][x[4]], x[6], acts(GOALS_ACT, x[8], x[9]), list(self.events(1, x[19], x[18])))
                     for x in self.t[GOAL][g[17]:g[17] + g[16]]]
            return (self.s(g[1]), goals, acts(GOALS_ACT, g[3], g[4]), acts(FAIL_ACT, g[22], g[23]),
                    [e for e in self.events(1, g[14], g[13]) if e[0] == GIVE_TODO or e[0] == 3], list(self.events(2, g[33], g[32])))
        rows, gives = defaultdict(list), defaultdict(dict)
        for k, g in enumerate(self.t[TODO]): rows[g[0]].append(k)
        shared = {n for n, v in rows.items() if n and any(content(k) != content(v[-1]) for k in v)}
        def look(giver, table, first, n):
            for at in range(first, first + n):
                kind, _, first_arg = self.t[table][at][:3]
                if kind == GIVE_TODO and self.t[5][first_arg][0] in shared:
                    gives[self.t[5][first_arg][0]].setdefault(giver, set()).add((table, at))
        for i in sorted(x for _, n, f, _ in self.t[GROUP] for x in range(f, f + n)):
            for _, op in self.options(i): look((0, i), 3, op[16], op[15])
        for k, g in enumerate(self.t[TODO]):
            look((1, k), 1, g[14], g[13]); look((1, k), 2, g[33], g[32])
            for x in self.t[GOAL][g[17]:g[17] + g[16]]: look((1, k), 1, x[19], x[18])
        for name in shared:
            if len(gives[name]) > len(rows[name]): raise SystemExit("cannot tell the to-dos named %08x apart" % name)
            for n, (k, at) in enumerate(zip(rows[name][:-1], [gives[name][x] for x in sorted(gives[name])])):
                new = self.t[TODO][k][0] = djb2("offline_%08x_%d" % (name, n)); self.todo[new] = k
                for table, e in at:
                    args = self.t[4][GIVE_TODO][1]; old = self.t[table][e][2]
                    self.t[table][e][2] = self.add(5, [new], *self.t[5][old + 1:old + args])
            self.todo[name] = rows[name][-1]
        return shared
    def line_up(self):
        """One added story at a time: earlier levels first, all after the game's own calls, with a pause between them."""
        for n, (_, _, i) in enumerate(sorted(self.queue)): self.wait(i, n + 1)
        self.pace_members(); self.pace_seasons()

    def wait(self, i, turn, *conds):
        w = self.t[CHAT][i]; w[14] = -turn & 0xFFFFFFFF; new = [list(c) for c in self.conds(i)] + [*conds, [PAUSE, 0, 0]]
        w[9], w[10] = len(new), self.add(COND, *new)
        for _, op in list(self.options(i)):
            if op[20] == NONE: self.event(op, TIMER, PAUSE, PAUSE_LENGTH, 0)

    def pace_members(self):
        """The members' stories, also one at a time: the next waits until the last one is over, or for a day."""
        for e in self.t[3]:
            if e[0] == TIMER and self.t[5][e[2]][0] == VIP_MONTH: self.t[5][e[2]:e[2] + 2] = [[VIP_BUSY], [PAUSE_LENGTH]]
        for n, (level, *talks) in enumerate(MEMBERS):
            for i in talks:
                w = self.t[CHAT][i]; keep = [list(c) for c in self.conds(i) if c[0] not in (LEVEL, VIP_MONTH)]
                w[9], w[10] = len(keep), self.add(COND, *keep)
                self.wait(i, len(self.queue) + n + 1, [LEVEL, level, 99], [djb2("6_club10ax"), 14, 99], [VIP_BUSY, 0, 0])
                if VIP_MONTH in self.sets[i] or i in (452, 453):
                    for _, op in list(self.options(i)):
                        if op[20] == NONE: self.event(op, TIMER, VIP_BUSY, DAY, 0)

    def open_seasons(self):
        """The ended events can be played at any time. Their to-dos ran out on a fixed day, which 20 marks."""
        for g in self.t[TODO]:
            if g[20]: g[19], g[20] = NONE, 0
        for x in DATED:
            for i in range(x[0], x[1] + 1) if isinstance(x, tuple) else (x,): self.change(i, DATE)

    def pace_seasons(self):
        """They ring last of all and in the order they first ran, the next one when the last is over, or after a day. A
        holiday's story goes first when the holiday is here, and its greetings come only then."""
        for n, (calls, ends, days) in enumerate(STORIES):
            for i in calls:
                self.wait(i, len(self.queue) + len(MEMBERS) + n + 1, [djb2("6_club10ax"), 14, 99], [SEASON_BUSY, 0, 0])
                for op in self.endings(i): self.event(op, TIMER, SEASON_BUSY, DAY, 0)
                if days: self.on_days(i, days, 0)
            for op in self.endings(*set(ends) - set(calls)): self.event(op, TIMER, SEASON_BUSY, PAUSE_LENGTH, 0)
        for calls, days in GREETINGS:
            for i in calls: self.on_days(i, days, 0); self.shut(i)

    def on_days(self, i, days, turn):
        """Copies of call i for certain days of every year. The days are (month * 100 + day), the last one included."""
        for year in YEARS:
            first, last = (calendar.timegm((year + (days[1] < days[0]) * n, d // 100, d % 100 + n, 0, 0, 0)) for n, d in enumerate(days))
            conds = [list(c) for c in self.conds(i) if c[0] not in (PAUSE, SEASON_BUSY)] + [[DATE, first, last]]
            w = list(self.t[CHAT][i]); w[9], w[10], w[14] = len(conds), self.add(COND, *conds), turn
            new = self.add(CHAT, w); self.t[GROUP].append([djb2("offline_%d_in_%d" % (i, year)), 1, new, 0])
