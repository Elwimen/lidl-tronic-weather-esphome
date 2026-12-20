#!/usr/bin/env python3
"""Generate ESPHome board files from Meshtastic's board definitions.

Every ESP32 / ESP32-S3 / -C3 / -C6 board that Meshtastic supports with an
SX126x (SX1261/62/68, LLCC68) or SX127x (SX1276/78, RFM95) radio becomes
boards/<arch>/<env>.yaml (and <env>-sx127x.yaml when the board also
exists with an SX127x module). Pins come from the board's variant.h, run
through the C preprocessor with that board's build flags, so #ifdef blocks
resolve as in the Meshtastic build; Arduino pin names (SDA_OLED, Vext, ...)
come from the board's pins_arduino.h (Meshtastic's own, else arduino-esp32's).

Inputs (shallow, sparse clones are enough):
  meshtastic/firmware          variants/ boards/
  espressif/arduino-esp32      variants/
  platformio/platform-espressif32  boards/

  python3 tools/gen_boards.py --meshtastic ../fw --arduino ../ard --pio ../pio

Needs gcc (only its preprocessor). Writes boards/ and boards/INDEX.md.
"""

import argparse
import configparser
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

ARCHES = {"esp32": "esp32", "esp32s3": "esp32s3", "esp32c3": "esp32c3", "esp32c6": "esp32c6"}
# ADC1 GPIOs (ADC2 can't be read while Wi-Fi is on).
ADC1 = {
    "esp32": set(range(32, 40)),
    "esp32s3": set(range(1, 11)),
    "esp32c3": set(range(0, 5)),
    "esp32c6": set(range(0, 7)),
}
# Hand-written board files in boards/ (the generator never writes them; listed
# in INDEX.md after the generated ones): file, title, radio, OLED, notes.
MANUAL = [
    ("esp32s3/seeed-xiao-s3-wio-sx1262.yaml", "Seeed XIAO ESP32-S3 + Wio-SX1262 kit", "SX1262", "-",
     "hand-written: the kit has no display (seeed-xiao-s3.yaml is the expansion-board build); "
     "tested on hardware"),
]
# GPIOs without internal pull-ups.
NO_PULLUP = {"esp32": set(range(34, 40))}
# External RF front-ends (PA + LNA) and their receive levels, from the
# comments in Meshtastic's variant.h files and src/mesh/LoRaFEMInterface.cpp.
FEM_RX = [
    ("LORA_PA_POWER", True),          # FEM LDO power
    ("LORA_GC1109_PA_EN", True),      # GC1109 CSD: chip on
    ("LORA_GC1109_PA_TX_EN", False),  # GC1109 CPS: PA off (don't care in RX)
    ("LORA_KCT8103L_PA_CSD", True),   # KCT8103L CSD: chip on
    ("LORA_KCT8103L_PA_CTX", False),  # KCT8103L CTX: LOW = receive through the LNA
    ("LORA_STATION_G3_LNA_EN", False),  # Station G3 LNA, active low
]
TCXO = {1.6: "1_6V", 1.7: "1_7V", 1.8: "1_8V", 2.2: "2_2V", 2.4: "2_4V", 2.7: "2_7V", 3.0: "3_0V", 3.3: "3_3V"}
SCREEN_OTHER = re.compile(r"^(ST77\d\d_|ILI9\d\d\d|TFT_|USE_EINK|HAS_TFT|USE_ST77|USE_ILI|EINK_|PIN_EINK|ST7701|HX8357|GxEPD|USE_TFT)")


def git_rev(path):
    try:
        return subprocess.check_output(["git", "-C", path, "log", "-1", "--format=%h %cs"], text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def read_ini(path):
    cp = configparser.ConfigParser(interpolation=None, strict=False)
    with open(path, encoding="utf-8", errors="replace") as f:
        cp.read_string(f.read())
    return cp


def _expand(ini, text, depth=0):
    """Expand ${section.key} references inside one platformio.ini."""
    if depth > 10:
        return text

    def sub(m):
        sec, key = m.group(1), m.group(2)
        if ini.has_section(sec) and key in ini[sec]:
            return _expand(ini, ini[sec][key], depth + 1)
        return ""  # section from another file (esp32s3_base, ...): not needed

    return re.sub(r"\$\{([^.}]+)\.([^}]+)\}", sub, text)


def _lookup(ini, sec, key, depth=0):
    """key of a section, following extends = within this file."""
    if depth > 10 or not ini.has_section(sec):
        return None
    if key in ini[sec]:
        return ini[sec][key]
    for base in ini[sec].get("extends", "").split(","):
        v = _lookup(ini, base.strip(), key, depth + 1)
        if v is not None:
            return v
    return None


def env_infos(ini):
    """Every [env:...] section with a board (own or inherited)."""
    out = []
    for sec in ini.sections():
        if not sec.startswith("env:"):
            continue
        board = _lookup(ini, sec, "board")
        if not board:
            continue
        flags = _expand(ini, _lookup(ini, sec, "build_flags") or "")
        flags = re.sub(r";.*", "", flags)
        defs = re.findall(r"-D\s*([A-Za-z_]\w*)(?:=(\S+))?", flags)
        incs = re.findall(r"-I\s*(variants/\S+)", flags)

        def meta(k):
            return (_lookup(ini, sec, "custom_meshtastic_" + k) or "").strip()

        out.append({
            "env": sec[4:],
            "board": board.strip(),
            "defs": defs,
            "incs": incs,
            "name": meta("display_name"),
            "support": meta("support_level"),
            "active": meta("actively_supported"),
        })
    return out


def board_json(board, mt, pio):
    for d in (os.path.join(mt, "boards"), os.path.join(pio, "boards")):
        p = os.path.join(d, board + ".json")
        if os.path.exists(p):
            with open(p, encoding="utf-8") as f:
                return json.load(f)
    return None


def pins_header(vdir, bj, ard):
    own = os.path.join(vdir, "pins_arduino.h")
    if os.path.exists(own):
        return own
    variant = (bj or {}).get("build", {}).get("variant")
    if variant:
        p = os.path.join(ard, "variants", variant, "pins_arduino.h")
        if os.path.exists(p):
            return p
    return None


def pins_as_macros(path):
    """static const uint8_t X = 5;  ->  #define X 5 (and keep plain #defines)."""
    out = []
    if not path:
        return "#define LOW 0\n#define HIGH 1\n"
    with open(path, encoding="utf-8", errors="replace") as f:
        for ln in f:
            m = re.match(r"\s*static\s+const\s+\w+\s+(\w+)\s*=\s*([^;]+);", ln)
            if m:
                out.append(f"#define {m.group(1)} {m.group(2).strip()}")
                continue
            m = re.match(r"\s*#define\s+(\w+)\s+(.+?)\s*(//.*)?$", ln)
            if m and m.group(1) != m.group(2).strip():
                out.append(f"#define {m.group(1)} {m.group(2)}")
    return "#define LOW 0\n#define HIGH 1\n" + "\n".join(out) + "\n"


# Meshtastic's fallbacks for ESP32-family boards whose variant.h leaves the
# LoRa SPI pins out (src/platform/esp32/architecture.h).
ESP32_LORA_DEFAULTS = """
#ifndef LORA_SCK
#define LORA_SCK 5
#endif
#ifndef LORA_MISO
#define LORA_MISO 19
#endif
#ifndef LORA_MOSI
#define LORA_MOSI 27
#endif
#ifndef LORA_CS
#define LORA_CS 18
#endif
"""


def preprocess(vdir, defs, pins_src, incs=()):
    """Macro table of variant.h after the preprocessor (missing headers stubbed)."""
    with tempfile.TemporaryDirectory() as tmp:
        stub = os.path.join(tmp, "stub")
        os.makedirs(stub)
        with open(os.path.join(tmp, "pins_conv.h"), "w") as f:
            f.write(pins_src)
        with open(os.path.join(tmp, "main.c"), "w") as f:
            f.write('#include "pins_conv.h"\n#include "variant.h"\n' + ESP32_LORA_DEFAULTS)
        args = ["gcc", "-E", "-dM", "-x", "c", "-I", tmp, "-I", vdir]
        for inc in incs:
            args += ["-I", inc]
        args += ["-I", stub]
        for k, v in defs:
            args.append(f"-D{k}={v}" if v is not None and v != "" else f"-D{k}")
        args.append(os.path.join(tmp, "main.c"))
        for _ in range(30):
            r = subprocess.run(args, capture_output=True, text=True)
            if r.returncode == 0:
                break
            m = re.search(r"fatal error: ([^:]+): No such file", r.stderr)
            if not m:
                raise RuntimeError(r.stderr.strip().splitlines()[-1] if r.stderr else "cpp failed")
            p = os.path.join(stub, m.group(1))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").close()
        else:
            raise RuntimeError("too many missing headers")
    macros = {}
    for ln in r.stdout.splitlines():
        m = re.match(r"#define (\w+)(?:\(.*?\))?(?: (.*))?$", ln)
        if m:
            macros[m.group(1)] = (m.group(2) or "").strip()
    return macros


MAX_GPIO = {"esp32": 39, "esp32s3": 48, "esp32c3": 21, "esp32c6": 30}


class Resolver:
    def __init__(self, macros, max_gpio=48):
        self.m = macros
        self.max_gpio = max_gpio  # higher numbers are IO-expander pins

    def defined(self, name):
        return name in self.m

    def value(self, name, depth=0):
        if name not in self.m or depth > 20:
            return None
        expr = self.m[name]
        expr = re.sub(r"//.*$", "", expr).strip()
        expr = re.sub(r"\((?:uint8_t|int8_t|int|gpio_num_t|uint32_t)\)", "", expr)
        expr = re.sub(r"\bGPIO_NUM_(\d+)\b", r"\1", expr)
        expr = re.sub(r"\bGPIO(\d+)\b", r"\1", expr)
        if expr in ("RADIOLIB_NC", "NOT_A_PIN", ""):
            return None

        def sub(mm):
            v = self.value(mm.group(0), depth + 1)
            if v is None:
                raise KeyError(mm.group(0))
            return repr(v)

        try:
            expr = re.sub(r"\b[A-Za-z_]\w*\b", sub, expr)
        except KeyError:
            return None
        expr = re.sub(r"(\d)[uUlLfF]+\b", r"\1", expr)
        if not re.fullmatch(r"[\d\s.+\-*/()]+", expr):
            return None
        try:
            return eval(expr, {"__builtins__": {}})  # digits and operators only
        except Exception:
            return None

    def pin(self, *names):
        for n in names:
            v = self.value(n)
            if isinstance(v, (int, float)) and 0 <= v <= self.max_gpio and float(v).is_integer():
                return int(v)
        return None


def yaml_name(s):
    return s.replace('"', "'")


def build(vdir, arch, rel, info, bj, R, sha):
    """Return list of (suffix, yaml_text, summary) for this variant, or raise ValueError(reason)."""
    has126 = [n for n in ("USE_SX1262", "USE_SX1268", "USE_LLCC68", "USE_SX1261") if R.defined(n)]
    has127 = R.defined("USE_RF95")
    if not has126 and not has127:
        radios = [n[4:] for n in R.m if n.startswith("USE_") and re.match(r"USE_(SX12|SX13|LR1|LR2|RF9)", n)]
        raise ValueError("radio not supported by ESPHome (" + (", ".join(sorted(radios)) or "none found") + ")")

    sck = R.pin("LORA_SCK", "SX126X_SCK", "SCK")
    miso = R.pin("LORA_MISO", "SX126X_MISO", "MISO")
    mosi = R.pin("LORA_MOSI", "SX126X_MOSI", "MOSI")
    if None in (sck, miso, mosi):
        raise ValueError("SPI pins not found")

    extra_flags = (bj or {}).get("build", {}).get("extra_flags", "")
    if isinstance(extra_flags, list):
        extra_flags = " ".join(extra_flags)
    cdc = R.value("ARDUINO_USB_CDC_ON_BOOT") == 1 or "ARDUINO_USB_CDC_ON_BOOT=1" in extra_flags
    flash = (bj or {}).get("upload", {}).get("flash_size", "4MB")
    if flash not in ("2MB", "4MB", "8MB", "16MB", "32MB"):
        flash = "4MB"

    variants = []
    if has126:
        cs = R.pin("SX126X_CS", "LORA_CS")
        rst = R.pin("SX126X_RESET", "LORA_RESET")
        busy = R.pin("SX126X_BUSY", "LORA_DIO2")
        dio1 = R.pin("SX126X_DIO1", "LORA_DIO1")
        if None in (cs, rst, busy, dio1):
            if not has127:
                raise ValueError("SX126x pins incomplete (cs/rst/busy/dio1)")
        else:
            hw = {"USE_SX1268": "sx1268", "USE_LLCC68": "llcc68", "USE_SX1261": "sx1261"}.get(has126[0], "sx1262")
            tv = R.value("SX126X_DIO3_TCXO_VOLTAGE")
            tcxo = TCXO.get(round(tv, 1)) if isinstance(tv, (int, float)) and tv > 0 else None
            radio = {
                "file": "radio_sx126x.yaml",
                "vars": dict(sck=sck, miso=miso, mosi=mosi, cs=cs, rst=rst, busy=busy, dio1=dio1, hw=hw,
                             rf_switch="true" if R.defined("SX126X_DIO2_AS_RF_SWITCH") else "false",
                             tcxo=tcxo or "NONE"),
                "pins": {cs, rst, busy, dio1, sck, miso, mosi},
                "chip": hw.upper(),
                "on": [("SX126X_RXEN", True), ("SX126X_POWER_EN", True), ("SX126X_TXEN", False),
                       ("SX126X_ANT_SW", True)] + FEM_RX,
            }
            variants.append(("", radio))
    if has127:
        cs = R.pin("LORA_CS")
        rst = R.pin("LORA_RESET")
        dio0 = R.pin("LORA_DIO0")
        if None not in (cs, rst, dio0):
            radio = {
                "file": "radio_sx127x.yaml",
                "vars": dict(sck=sck, miso=miso, mosi=mosi, cs=cs, rst=rst, dio0=dio0),
                "pins": {cs, rst, dio0, sck, miso, mosi},
                "chip": "SX127x",
                "on": [("LORA_RXEN", True), ("LORA_TXEN", False), ("RF95_PA_EN", False)] + FEM_RX,
            }
            variants.append(("-sx127x" if variants else "", radio))
    if not variants:
        raise ValueError("radio pins incomplete")

    out = []
    for suffix, radio in variants:
        used = set(radio["pins"])
        notes = []
        lines = []
        w = lines.append
        title = info["name"] or info["env"]
        w(f"# {title} - {radio['chip']}")
        w(f"# From Meshtastic {rel} (env {info['env']}, meshtastic/firmware {sha}).")
        w("# Generated by tools/gen_boards.py - edit the generator, not this file.")
        w("")
        w("esp32:")
        w(f"  variant: {arch}")
        w(f"  flash_size: {flash}")
        w("  framework:")
        w("    type: esp-idf")
        w("")
        if arch != "esp32" and cdc:
            w("logger:")
            w("  hardware_uart: USB_SERIAL_JTAG")
            w("")

        # Power/RF-switch pins that must sit at a level for receiving.
        gpio_on = []
        for name, level in radio["on"]:
            p = R.pin(name)
            if p is not None and p not in used:
                gpio_on.append((name.lower(), p, level))
                used.add(p)
        if any(R.pin(n) is not None for n, _ in FEM_RX):
            notes.append("RF front-end (LNA/PA) pins set for receive from Meshtastic's variant notes; "
                         "not tested on this board")
        vext = R.pin("VEXT_ENABLE")
        if vext is not None and vext not in used:
            on_val = R.value("VEXT_ON_VALUE")
            gpio_on.append(("vext", vext, on_val != 0 if on_val is not None else False))
            used.add(vext)

        # Display: SSD1306/SH1106 128x64 on I2C.
        oled = None
        sda, scl = R.pin("I2C_SDA"), R.pin("I2C_SCL")
        other_screen = any(SCREEN_OTHER.match(n) for n in R.m)
        if R.defined("USE_SH1106"):
            oled = "SH1106_128X64"
        elif R.defined("USE_SSD1306"):
            oled = "SSD1306_128X64"
        elif not other_screen and sda is not None and R.value("HAS_SCREEN") != 0:
            oled = "SSD1306_128X64"
            notes.append("OLED not declared by Meshtastic (detected at runtime there): "
                         "assumed SSD1306 on I2C_SDA/SCL; harmless if absent")
        if oled and (sda is None or scl is None or sda in used or scl in used):
            notes.append("OLED left out: I2C pins missing or shared with the radio")
            oled = None
        elif oled:
            used |= {sda, scl}
        elif other_screen:
            notes.append("display not supported here (TFT/e-paper); web UI and Home Assistant only")

        w("packages:")
        w("  radio: !include")
        w(f"    file: ../../packages/{radio['file']}")
        w("    vars:")
        for k, v in radio["vars"].items():
            w(f"      {k}: {v}")
        if oled:
            w("  oled: !include")
            w("    file: ../../packages/oled.yaml")
            w("    vars:")
            w(f"      sda: {sda}")
            w(f"      scl: {scl}")
            w(f"      model: {oled}")
        w("")
        rst_oled = R.pin("RESET_OLED")
        if oled and rst_oled is not None and rst_oled not in used:
            used.add(rst_oled)
            w("display:")
            w("  - id: !extend oled")
            w(f"    reset_pin: {rst_oled}")
            w("")

        # Battery voltage.
        sensors = []
        bat = R.pin("BATTERY_PIN")
        mult = R.value("ADC_MULTIPLIER")
        if bat is not None and bat not in used and bat in ADC1[arch] and isinstance(mult, (int, float)):
            used.add(bat)
            adc_ctrl = R.pin("ADC_CTRL")
            if adc_ctrl is not None and adc_ctrl not in used:
                en = R.value("ADC_CTRL_ENABLED")
                gpio_on.append(("adc_ctrl", adc_ctrl, en != 0 if en is not None else True))
                used.add(adc_ctrl)
            sensors += [
                "  - platform: adc",
                "    id: board_battery",
                "    name: Receiver battery",
                f"    pin: {bat}",
                "    attenuation: 12db",
                "    filters:",
                f"      - multiply: {mult:.3f}   # Meshtastic ADC_MULTIPLIER",
                "    accuracy_decimals: 2",
                "    update_interval: 60s",
                "    entity_category: diagnostic",
                "    web_server: {sorting_group_id: grp_device, sorting_weight: 5}",
            ]
        elif bat is not None:
            notes.append("battery voltage left out (pin not on ADC1, shared, or no multiplier)")

        if gpio_on:
            w("switch:")
            for name, p, level in gpio_on:
                w("  - platform: gpio")
                w(f"    id: {name}_pin")
                w(f"    pin: {p}")
                w(f"    restore_mode: {'ALWAYS_ON' if level else 'ALWAYS_OFF'}")
                w("    internal: true")
            w("")

        led = R.pin("LED_POWER", "LED_PIN", "PIN_LED")
        if led is not None and led not in used:
            used.add(led)
            inv = R.value("LED_STATE_ON") == 0
            w("status_led:")
            w("  pin:")
            w(f"    number: {led}")
            if inv:
                w("    inverted: true")
            w("")

        btn = R.pin("BUTTON_PIN")
        if btn is not None and btn not in used and oled:
            used.add(btn)
            pull = btn not in NO_PULLUP.get(arch, set())
            w("binary_sensor:")
            w("  - platform: gpio")
            w("    id: user_button")
            w("    name: User button")
            w("    internal: true")
            w("    pin:")
            w(f"      number: {btn}")
            w("      inverted: true")
            w(f"      mode: {{input: true, pullup: {'true' if pull else 'false'}}}")
            w("    on_press:")
            w("      - display.page.show_next: oled")
            w("      - component.update: oled")
            w("")

        if sensors:
            w("sensor:")
            lines.extend(sensors)
            w("")

        if notes:
            lines[3:3] = ["# Notes:"] + [f"#  - {n}" for n in notes]
        out.append((suffix, "\n".join(lines).rstrip() + "\n", {
            "title": title, "chip": radio["chip"], "oled": oled or "-", "notes": notes,
            "support": info["support"], "active": info["active"],
        }))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--meshtastic", required=True)
    ap.add_argument("--arduino", required=True)
    ap.add_argument("--pio", required=True)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "boards"))
    a = ap.parse_args()
    if not shutil.which("gcc"):
        sys.exit("gcc not found")
    sha = git_rev(a.meshtastic)
    out = os.path.abspath(a.out)
    made, skipped = [], []
    for arch in ARCHES:
        adir = os.path.join(a.meshtastic, "variants", arch)
        if not os.path.isdir(adir):
            continue
        for v in sorted(os.listdir(adir)):
            vdir = os.path.join(adir, v)
            rel = f"variants/{arch}/{v}"
            if not os.path.exists(os.path.join(vdir, "variant.h")):
                continue
            ini = os.path.join(vdir, "platformio.ini")
            infos = env_infos(read_ini(ini)) if os.path.exists(ini) else []
            if not infos:
                skipped.append((rel, "no platformio env with a board"))
                continue
            for info in infos:
                bj = board_json(info["board"], a.meshtastic, a.pio)
                try:
                    incs = [os.path.join(a.meshtastic, i) for i in info["incs"]]
                    macros = preprocess(vdir, info["defs"], pins_as_macros(pins_header(vdir, bj, a.arduino)), incs)
                    results = build(vdir, arch, rel, info, bj, Resolver(macros, MAX_GPIO[arch]), sha)
                except (ValueError, RuntimeError) as e:
                    skipped.append((f"{rel} [{info['env']}]", str(e)))
                    continue
                os.makedirs(os.path.join(out, arch), exist_ok=True)
                for suffix, text, summ in results:
                    fname = f"{arch}/{info['env']}{suffix}.yaml"
                    with open(os.path.join(out, fname), "w") as f:
                        f.write(text)
                    made.append((fname, summ))
    with open(os.path.join(out, "skipped.txt"), "w") as f:
        f.write(f"# Meshtastic variants not generated (meshtastic/firmware {sha})\n")
        for rel, why in skipped:
            f.write(f"{rel}: {why}\n")
    with open(os.path.join(out, "generated.json"), "w") as f:
        json.dump({"meshtastic": sha, "boards": {n: s for n, s in made}}, f, indent=1)
    with open(os.path.join(out, "INDEX.md"), "w") as f:
        f.write("# Boards\n\n")
        f.write(f"Generated by `tools/gen_boards.py` from meshtastic/firmware {sha}. "
                "Use the file in `packages: board: !include boards/<file>`.\n\n")
        f.write("All files pass `esphome config`; the radio settings were tested on hardware "
                "only on the LilyGO T3-S3 (SX1262). Notes say what else is unverified.\n\n")
        f.write("| Board | File | Radio | OLED | Notes |\n|---|---|---|---|---|\n")
        for fname, summ in sorted(made, key=lambda x: (x[1]["title"].lower(), x[0])):
            notes = "; ".join(summ["notes"]).replace("|", "/")
            f.write(f"| {summ['title']} | `{fname}` | {summ['chip']} | {summ['oled']} | {notes} |\n")
        f.write("\nHand-written (not from Meshtastic, kept by the generator):\n\n")
        f.write("| Board | File | Radio | OLED | Notes |\n|---|---|---|---|---|\n")
        for fname, title, chip, oled, notes in MANUAL:
            f.write(f"| {title} | `{fname}` | {chip} | {oled} | {notes} |\n")
        f.write(f"\nNot generated: see `skipped.txt` ({len(skipped)} variants: radios ESPHome "
                "can't drive, such as SX1280/LR11xx/LR2021, or radio pins on an IO expander).\n")
    print(f"{len(made)} board files, {len(skipped)} variants skipped (boards/skipped.txt)")


if __name__ == "__main__":
    main()
