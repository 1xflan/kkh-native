"""Point your own copy of the APK at the local server, and fill in its missing art if given a 12.2.1 APK.
Usage: patch_apk.py in.apk out.apk|out.kkh [kkh-12.2.1.apk [art.blpk]]"""
import json, pathlib, re, struct, sys, zipfile
sys.path.insert(0, str(pathlib.Path(__file__).parent))
import fix_content, fix_quests, gift_art
from merge_content import expansion, merge

LOCAL = b"http://127.0.0.1:8377"
# Plain C strings: NUL-pad. The rest sit inside JSON text, so pad with a path instead.
CSTR = [b"https://kkh-phalcon-prod.blammoservers.com", b"http://kandk.blammoservers.com",
        b"https://kkh-assets.blammoservers.com"]
JSON = re.compile(rb"https://(?:kkh\.prod\.g[vs]s\.gluops\.com|prd1\.[a-z.-]*(?:glulive|ea-mct-live)\.com)")

# arm64 instruction patches for 13.6.1: (file offset, original, replacement, why)
CODE = [
    (0x5a6040, "080a8052",
     "28178452",
     "plain-HTTP port was hardcoded to 80"),
    (0x4b7e0c, "f70700b4085d8d526877a0728802088b080140b948070034",
     "1f2003d5f50314aa1f2003d51f2003d51f2003d51f2003d5",
     "MakePurchase: skip the store-available checks, keep the scene pointer"),
    (0x4b7e8c, "882e42b9c8030034e8630091ee79f497f30f40f981220291e0030091168af497680240f9080d40f9e1030091e00313aa00013fd6",
     "810240b9e00314aae2031faae3031faae40315aae5031f2a277df497e00315aae1031f2ae2031f2ae3031f2ab28df49713000014",
     "MakePurchase: call StardomIAP_RewardIAP and save instead of opening Google Play"),
    (0x47f5b8, "20030034",
     "19000014",
     "Shop: open from the start instead of unlocking at level 3"),
    (0x4b7654, "c8010034", "0e000014",
     "Shop: always take the offline path below"),
    (0x4b768c, "a80640b9280a003528008052a80600b9ffff02a9ff1300f9a80a40b928040034086d9e520877a072f4031faa7302088b",
     "ac0240b928008052a80200b9a90a40b9c9000034aaf20891480100b94ae1099129050071a1ffff544cfdff34e8ffff17",
     "Shop: mark every pack as available instead of asking Google Play"),
    (0x4b86a4, "aa2800d009d108914a111891",
     "001f009000081891c0035fd6",
     "Shop: show every real-money price as FREE"),
    (0x3742e8, "ffc303d1f85f0ba9f6570ca9f44f0da9fd7b0ea9fd83039158d03bd5081740f9a8831cf8080440b968010034081740f9a9835cf81f0109eb810c0054fd7b4ea9f44f4da9f6574ca9f85f4ba9ffc30391c0035fd628008052f40300aa080400b9",
     "ff8301d1f35304a9fd7b05a9080040b908020035e08700a9ff1b00b9e31300f9202a00b000280b911ca4f997f30300aa28008052e81700f9f31f00f9e0030091e1a30091020d0094e00313aa679af997f35344a9fd7b45a9ff830191c0035fd6",
     "Shop: read the pack list below instead of asking the server for it"),
    (0x566f24, "ffc300d1f44f01a9", "e0031f2ac0035fd6",
     "Facebook: never available, so the game never asks to log in"),
    (0x4ce1b0, "e0031f2a", "20008052",
     "Rating: treat the prompt as already shown (projects and quests)"),
    (0x4ce13c, "e1010054", "0f000014",
     "Rating: no prompt after the fame level-up window"),
    (0x4ce22c, "e1000054", "07000014",
     "Rating: no prompt on fame level-up"),
    (0x4cf748, "20050034", "1f2003d5",
     "Facebook: no \"tell your friends?\" after a fame level-up (1 of 2)"),
    (0x4cf760, "68100035", "83000014",
     "Facebook: no \"tell your friends?\" after a fame level-up (2 of 2)"),
    (0x467f5c, "7d19f697", "1f2003d5",
     "Stories: do not throw the player out of Stories mode"),
    (0x374500, "03000014080040f9081140f900013fd6e803403928010036e00b40f9d98ff997e8634039",
     "292340f9290140b9eaf09152ca71b9723f010a6b410000543f2700b9282740b994990614",
     "Stories: a Stories job left waiting in the normal game is dropped (helper)"),
    (0x51ab6c, "282740b9", "6566f917",
     "Stories: call that helper before asking \"Ready to start?\""),
    (0x3d7180, "432600f0", "032600f0",
     "Toolbar: the Squads button (needs the server) opens Stories instead (1 of 8)"),
    (0x3d718c, "63180991", "631c2191",
     "Toolbar: the Squads button (needs the server) opens Stories instead (2 of 8)"),
    (0x3d97f4, "412600b0", "012600b0",
     "Toolbar: the Squads button (needs the server) opens Stories instead (3 of 8)"),
    (0x3d97f8, "21180991", "211c2191",
     "Toolbar: the Squads button (needs the server) opens Stories instead (4 of 8)"),
    (0x3dbb70, "212600f0", "e12500f0",
     "Toolbar: the Squads button (needs the server) opens Stories instead (5 of 8)"),
    (0x3dbb74, "21180991", "211c2191",
     "Toolbar: the Squads button (needs the server) opens Stories instead (6 of 8)"),
    (0x3c9be0, "41059c52011fa472", "a1088e52a120ab72",
     "Toolbar: the Squads button (needs the server) opens Stories instead (7 of 8)"),
    (0x3c9bd4, "41059c52011fa472", "a1088e52a120ab72",
     "Toolbar: the Squads button (needs the server) opens Stories instead (8 of 8)"),
    (0x50ac10, "0912a0721400098ba8031af8880240b9484d00351bc19252f90307aaf703062afa03052af603042afc0303aaf80300aaf50301aa9b0da07228008052e21300f9880200b9860000341b031b8b", "fd7bbea9e00701a9280040f9698e8ed2e94daef229adccf269eeebf21f0109eba1000054a1088e52a120ab720543f397a0000034e00741a9e2031f2afd7bc2a8482af317fd7bc2a8c0035fd6",
     "Stories: the button waits until the game's opening turns on the toolbar (helper)"),
    (0x3dbb90, "78e6f797", "20bc0494",
     "Stories: call that helper when a toolbar button is pressed"),
    (0x3660f8, "813f965281b2ab72", "a1109452617fa672",
     "Stories: use the normal toolbar layout, the Stories one is not in the game (jobs)"),
    (0x366108, "c1d38e528173ab72", "c1239b5281c0ae72",
     "Stories: use the normal toolbar layout, the Stories one is not in the game (places)"),
    (0x55c238, "2920a99b090100b4", "3f04003100010054",
     "Pictures: an animation that is not in the game shows its first frame, no crash"),
    (0x374530, "e803403928ff0737e8634039e8000037f41f40f9d40100b519000014f30300aae863403968ff0736e01740f9c98ff997f41f40f9d40000b51100001401000014f30300aaf41f40f9b40100b488220091",
     "fd7bbea9f30b00f9ff4308d1f30300aae80300910914403809150038c9ffff35890e805209f11f78e0030091159ef99780000035e0030091e10313aad59bf997ff430891f30b40f9fd7bc2a8c0035fd6",
     "Save: write to a second file and swap it in when complete, so being closed midway can't spoil it (helper)"),
    (0x592ec8, "ba23f197", "9a85f797",
     "Save: call that helper"),
    (0x50abe4, "fc6fbaa9", "c0035fd6",
     "Save: no crashing report to the developers, so a spoiled save falls back to the game's own backups"),
    (0x48373c, "ff0307d1fcc300f9f65719a9f44f1aa9fd7b1ba9fdc3069154d03bd5881640f909c59252890da0721500098ba8831cf8f30300aa", "fd7bbea9f30b00f9f30300aa41579352e1a1a3722200805283adf597089787524871a0726002088bf30b40f9fd7bc2a88573f517",
     "VIP: everyone is a member. Set here on every start and return, instead of asking the server"),
    (0x50abf0, "f65703a9f44f04a9fd7b05a9fd430191ff0330d153d03bd5681640f9", "07c4a2d30000000000000000002f6859005786f40000000000000000",
     "VIP: the Gold membership, 2017 to 2100 (in the unused error report)"),
    (0x51b3f0, "f50301aa", "15c0f710",
     "VIP: always use that membership"),
    (0x51b484, "fff0f297", "60008052",
     "VIP: it is the highest of the three kinds"),
    (0x511634, "a30240b9a00302d163010094c11c00d0221d00d0e32500b0280080529600805200e4006f21a4039142f40091",
     "88a18452a80208cb080540b9a10640b91f01016be0080054962240b9e00313aa4f09f397962200b942000014",
     "Stories: starting a first chapter clears leftovers of that story, instead of reporting to the studio"),
    (0x89ed65, "73657474696e67735f616e64726f6964", "73657474696e67732e73746362000000",
     "Settings: open the current page (repaired by fix_content) instead of an old one for games without Facebook"),
    (0x4a61d8, "29010034", "c9020034",
     "Stories: Squads, which never start without the server, no longer swallow every drag, so the menu scrolls"),
    (0x514fc8, "29010034", "a9010034",
     "Stories: a chapter that costs nothing is ready to play, also in a save where it still had a price"),
    (0x51506c, "a8010034", "e8000034",
     "Stories: the same for the last chapter of a story"),
    (0x50ac60, "11000014882695522853a0720803088b22008052e00318aae1031f2ae3031f2a1f0100b9", "f30300aa08ca00b009814db92a1100122905001109810db90821369100792af8c0035fd6",
     "Lists: note each list that is being shown, for the native versions' keyboard control (in the unused error report)"),
    (0x591798, "f30300aa", "32e5fd97",
     "Lists: call that helper on every update of a list"),
    (0x51618c, "20008052", "00008052",
     "Sale pages: the game's own \"are promotions allowed now?\" check always says no"),
]

# The pack list the server used to send. It replaces the style sheet of a developer test page
# that the released game never opens. Names are products from iap_setup, pictures from iap_panels_new.
SHOP_AT, SHOP_ROOM, SHOP_OLD = 0x8b92ca, 11860, b"background-color: transparent; border: 1px solid"
SHOP = {
    "stars": ["SMALL_STAR_PACK", "MEDIUM_STAR_PACK", "LARGE_STAR_PACK", "XL_STAR_PACK", "HUGE_STAR_PACK", "PREMIUM_STAR_PACK"],
    "cash": ["SMALL_CASH_STACK", "MEDIUM_CASH_STACK", "LARGE_CASH_STACK", "XL_CASH_STACK", "GIANT_PILE_OF_CASH"],
    "energy": ["QUICK_ENERGY_BONUS", "BIG_ENERGY_BONUS", "QUICK_ENERGY_SPECIAL2", "PREMIUM_ENERGY_SPECIAL"],
    "diamonds": ["DIAMOND_PACK_1", "DIAMOND_PACK_2", "DIAMOND_PACK_3"],
}

def shop_json():
    art = {"diamonds": "diamond"}
    tabs = {tab: {"com.glu.stardomkim." + p: {"visual": f"{art.get(tab, tab)}_{n}", "sort": n}
                  for n, p in enumerate(packs, 1)} for tab, packs in SHOP.items()}
    return json.dumps(tabs, separators=(",", ":")).encode()

# Purchases finish at once now, so the "Confirming purchase" cover must never appear: nothing would
# remove it. Each address is a call to UI_EnableWaitScreenInt (0x1ec900), replaced by a no-op.
WAIT_COVER = [
    0x47f1a8, 0x32eb30, 0x305978, 0x451a6c, 0x457f90, 0x47d340,
    0x44eef4, 0x34758c, 0x38cdbc, 0x51b8b8, 0x2c1f54, 0x348dcc,
]

def patch_code(d):
    d = bytearray(d)
    for at in WAIT_COVER:
        call = 0x94000000 | ((0x1ec900 - at) // 4 & 0x3ffffff)
        if int.from_bytes(d[at:at + 4], "little") != call:
            sys.exit(f"unexpected code at {at:#x}; this patcher only supports 13.6.1")
        d[at:at + 4] = bytes.fromhex("1f2003d5")
    spans = sorted((off, off + len(new) // 2) for off, _, new, _ in CODE)
    for (_, end), (start, _) in zip(spans, spans[1:]):
        if start < end:
            sys.exit(f"two changes overlap at {start:#x}")
    for off, old, new, why in CODE:
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        if d[off:off + len(old)] != old:
            sys.exit(f"unexpected code at {off:#x}; this patcher only supports 13.6.1")
        d[off:off + len(new)] = new
        print(" ", why)
    shop = shop_json()
    if not d.startswith(SHOP_OLD, SHOP_AT) or len(shop) >= SHOP_ROOM:
        sys.exit("no room for the shop list; this patcher only supports 13.6.1")
    d[SHOP_AT:SHOP_AT + SHOP_ROOM] = shop.ljust(SHOP_ROOM, b"\0")
    return bytes(d)

def patch_lib(d):
    n = 0
    for host in CSTR:
        def sub(m):
            new = LOCAL + m.group(1)
            return new + b"\0" * (len(m.group(0)) - len(new))
        d, k = re.subn(re.escape(host) + rb"([\x21-\x7e]*)", sub, d); n += k
    d, k = JSON.subn(lambda m: (LOCAL + b"/").ljust(len(m.group(0)), b"_"), d)
    return d, n + k

def build(src, dst, old=None, art=None):
    """dst: an .apk for the emulator version, or a .kkh with only the game's data and engine for the native one."""
    native = str(dst).endswith(".kkh"); old = zipfile.ZipFile(old) if old else None; art = pathlib.Path(art) if old and art else None
    with zipfile.ZipFile(src) as zi, zipfile.ZipFile(dst, "w") as zo:
        def put(info, d):
            o = zipfile.ZipInfo(info.filename, info.date_time); o.compress_type, o.external_attr = info.compress_type, info.external_attr
            if native:      # data starts on a multiple of 16: the game reads it in place
                pad = -(zo.fp.tell() + 30 + len(o.filename.encode())) % 16
                if pad: pad += 16 if pad < 4 else 0; o.extra = struct.pack("<HH", 0xD935, pad - 4) + bytes(pad - 4)
            zo.writestr(o, d, compresslevel=6)
        for i in zi.infolist():
            if re.match(r"META-INF/(MANIFEST\.MF|.*\.(SF|RSA|DSA|EC))$", i.filename):
                continue
            if i.filename.startswith("lib/armeabi"):  # emulator images only run the arm64 build
                continue
            if native and (i.is_dir() or not (i.filename.startswith("assets/") or i.filename == "lib/arm64-v8a/libstardomkim.so")):
                continue
            d = zi.read(i)
            if i.filename.endswith("/libstardomkim.so"):
                size = len(d); d, n = patch_lib(d)
                d = patch_code(d)
                assert len(d) == size and n >= 9, (i.filename, n)
                print(i.filename, n, "addresses redirected")
            if i.filename == "assets/data.blpk":
                d, n = merge(d, expansion(old) if old else None, [zi.read("assets/data_load.blpk")],
                             {fix_quests.QUESTS: fix_quests.fix, **fix_content.fixes(bool(old), bool(art))}, gift_art.files())
                print("Quests: Simon's second talk no longer needs VIP")
                print(i.filename, n, "missing files added")
                if art:
                    d, n = merge(d, art.read_bytes(), [zi.read("assets/data_load.blpk")]); print(i.filename, n, "pictures added")
            put(i, d)
        if old:
            for name in sorted(set(old.namelist()) - set(zi.namelist())):
                if re.fullmatch(r"assets/[^/]+\.mp3", name):
                    i = zipfile.ZipInfo(name); i.compress_type = zipfile.ZIP_STORED; put(i, old.read(name))

if __name__ == "__main__":
    build(*sys.argv[1:])
