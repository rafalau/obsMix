# obsMix plugin for StreamController (Stream Deck on Linux; docs/27).
#
# - obsMix Shortcut (as the program of reference does, the same as the Windows plugin): the key only tells
#   obsMix it was pressed (/api/streamdeck?press=<deck serial>:<column>,<row>&label=Key N (deck)); what it does
#   is set in obsMix (Shortcuts > Add > Stream Deck > Find). obsMix also says what each key shows: title
#   and tally (GET /api/streamdeck, JSON).
# - obsMix Function: the key runs an obsMix function through its control API
#   (http://<host>:<port>/api/?Function=...&Input=...&Value=..., the same as Shortcuts and Triggers).
#   A key with an input shows a tally: red while the input is on air (Output or an Overlay), green
#   while it is in Preview.
# - obsMix Push to Talk.
# One thread reads obsMix's state every 300 ms for all keys.
import json
import os
import threading
import time
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

from loguru import logger as log

from src.backend.PluginManager.PluginBase import PluginBase
from src.backend.PluginManager.ActionHolder import ActionHolder
from src.backend.PluginManager.ActionInputSupport import ActionInputSupport
from src.backend.PluginManager.InputBases import KeyAction
from src.backend.DeckManagement.InputIdentifier import Input

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, GLib, Gtk

PLUGIN_DIR = os.path.dirname(os.path.abspath(__file__))
DEFAULT_ADDRESS = "127.0.0.1:8088"
RED = [200, 0, 0, 255]
GREEN = [0, 150, 40, 255]
NONE = [0, 0, 0, 0]


def load_functions():
    try:
        with open(os.path.join(PLUGIN_DIR, "functions.json")) as f:
            groups = json.load(f)
        return [name for g in groups for name in g["functions"]]
    except Exception as e:
        log.error(f"obsMix: functions.json: {e}")
        return ["Cut"]


FUNCTIONS = load_functions()


def api_base(address):
    address = (address or DEFAULT_ADDRESS).strip()
    if "://" not in address:
        address = "http://" + address
    if ":" not in address.split("://", 1)[1]:
        address += ":8088"
    return address.rstrip("/") + "/api/"


def find_input(state, want):
    """The input a key names: its key (UUID), number or title, as the API takes it."""
    want = str(want or "").strip()
    if not state or want in ("", "0", "-1"):
        return None
    for i in state["inputs"]:
        if want == i["title"] or want.lower() in (i["number"].lower(), i["key"].lower()):
            return i
    return None


def input_choices(state, saved, with_special=True):
    """(value, label) for an Input list: (none) / Preview / Output and obsMix's inputs."""
    choices = [("", "(none)"), ("0", "Preview"), ("-1", "Output")] if with_special else []
    # The Hidden Inputs (H1, H2...) after the others, as in obsMix.
    for i in sorted(state["inputs"] if state else [], key=lambda i: i["number"].startswith("H")):
        choices.append((i["key"], f'{i["number"]}  {i["title"]}'))
    if saved and saved not in [c[0] for c in choices]:
        choices.append((saved, f"{saved} (not in obsMix now)"))
    return choices


def run_api(base, params):
    url = base + "?" + urllib.parse.urlencode(params, quote_via=urllib.parse.quote)
    try:
        with urllib.request.urlopen(url, timeout=2) as r:
            return r.status == 200
    except Exception as e:
        log.warning(f"obsMix: {url}: {e}")
        return False


def read_deck(base, press=None, label=None, timeout=1.5, released=False):
    """obsMix's Stream Deck keys ({"keys": {id: {"title", "tally"}}, "finding"}); a press (or, released,
    the key let go) first when given."""
    url = base + "streamdeck"
    if press:
        url += "?" + urllib.parse.urlencode({"release" if released else "press": press, "label": label or ""}, quote_via=urllib.parse.quote)
    try:
        with urllib.request.urlopen(url, timeout=timeout) as r:
            return json.loads(r.read()) if r.status == 200 else None
    except Exception:
        return None


def microphone(live, size=256):
    """A microphone drawn for the key: white on red when the sound is on, grey and crossed when off."""
    from PIL import Image, ImageDraw
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    s = size / 256
    colour = (255, 255, 255, 255) if live else (150, 150, 150, 255)
    w = int(14 * s)
    d.rounded_rectangle([96 * s, 40 * s, 160 * s, 150 * s], radius=int(32 * s), fill=colour)
    d.arc([72 * s, 80 * s, 184 * s, 182 * s], start=0, end=180, fill=colour, width=w)
    d.line([128 * s, 182 * s, 128 * s, 212 * s], fill=colour, width=w)
    d.line([96 * s, 214 * s, 160 * s, 214 * s], fill=colour, width=w)
    if not live:
        d.line([66 * s, 40 * s, 190 * s, 214 * s], fill=(230, 60, 60, 255), width=int(16 * s))
    return img


def read_state(base, timeout=1.0):
    """obsMix's state: inputs (key, number, title), active, preview, overlays. None when unreachable.
    Hidden=1: the Hidden Inputs too, numbered H1, H2... (also in active, preview and overlays)."""
    try:
        with urllib.request.urlopen(base + "?Hidden=1", timeout=timeout) as r:
            root = ET.fromstring(r.read())
    except Exception:
        return None
    inputs = []
    node = root.find("inputs")
    for i in (node if node is not None else []):
        inputs.append({"key": i.get("key", ""), "number": i.get("number", ""), "title": i.get("title", ""),
                       "muted": i.get("muted", "False") == "True"})
    overlays = [o.text or "" for o in root.iter("overlay")]
    return {
        "inputs": inputs,
        "active": (root.findtext("active") or "").strip(),
        "preview": (root.findtext("preview") or "").strip(),
        "overlays": [o.strip() for o in overlays if o and o.strip()],
    }


class Tally:
    """One thread reading the state of each obsMix in use, every 300 ms, while keys need it."""

    def __init__(self):
        self.lock = threading.Lock()
        self.actions = set()
        self.states = {}
        self.thread = threading.Thread(target=self.run, daemon=True, name="obsMix tally")
        self.thread.start()

    def add(self, action):
        with self.lock:
            self.actions.add(action)

    def remove(self, action):
        with self.lock:
            self.actions.discard(action)

    def state(self, base):
        with self.lock:
            return self.states.get(base)

    def run(self):
        while True:
            with self.lock:
                actions = list(self.actions)
            shortcuts = [a for a in actions if isinstance(a, ShortcutAction)]
            others = [a for a in actions if not isinstance(a, ShortcutAction)]
            decks = {b: read_deck(b, timeout=0.8) for b in {a.base() for a in shortcuts}}
            for a in shortcuts:
                try:
                    a.show_deck(decks.get(a.base()))
                except Exception as e:
                    log.debug(f"obsMix deck: {e}")
            bases = {a.base() for a in others if a.wants_tally()}
            states = {b: read_state(b, timeout=0.8) for b in bases}
            with self.lock:
                self.states.update(states)
            for a in others:
                try:
                    a.show_tally(states.get(a.base()) if a.wants_tally() else None)
                except Exception as e:
                    log.debug(f"obsMix tally: {e}")
            time.sleep(0.3)


TALLY = Tally()


class FunctionAction(KeyAction):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.shown = None

    # --- settings ---------------------------------------------------------------------------
    def setting(self, name, default=""):
        return self.get_settings().get(name, default)

    def put(self, name, value):
        s = self.get_settings()
        s[name] = value
        self.set_settings(s)

    def base(self):
        return api_base(self.setting("address", DEFAULT_ADDRESS))

    def wants_tally(self):
        inp = str(self.setting("input", "")).strip()
        return self.setting("tally", True) and inp not in ("", "0", "-1")

    # --- life -------------------------------------------------------------------------------
    def on_ready(self):
        self.shown = None
        TALLY.add(self)
        if not self.wants_tally():
            self.set_background_color(NONE)

    def on_remove(self):
        TALLY.remove(self)

    def on_removed_from_cache(self):
        TALLY.remove(self)

    # --- the key ------------------------------------------------------------------------------
    # The other key events: nothing (StreamController 1.5 passes them a data argument).
    def on_key_up(self, *args):
        pass

    def on_key_short_up(self, *args):
        pass

    def on_key_hold_start(self, *args):
        pass

    def on_key_hold_stop(self, *args):
        pass

    def on_key_down(self, *args):
        function = self.setting("function", "")
        if not function:
            self.show_error(duration=1)
            return
        params = {"Function": function}
        if str(self.setting("input", "")).strip():
            params["Input"] = str(self.setting("input")).strip()
        if str(self.setting("value", "")).strip():
            params["Value"] = str(self.setting("value")).strip()
        base = self.base()
        threading.Thread(target=lambda: run_api(base, params) or self.show_error(duration=1), daemon=True).start()

    def show_tally(self, state):
        colour = NONE
        if state:
            i = find_input(state, self.setting("input", ""))
            n = i["number"] if i else ""
            if n and (state["active"] == n or n in state["overlays"]):
                colour = RED
            elif n and state["preview"] == n:
                colour = GREEN
        if colour != self.shown:
            self.shown = colour
            self.set_background_color(colour)

    # --- configuration ------------------------------------------------------------------------
    def get_config_rows(self):
        rows = []

        functions = Gtk.StringList.new(FUNCTIONS)
        function_row = Adw.ComboRow(title="Function", subtitle="type to search", model=functions)
        function_row.set_enable_search(True)
        function_row.set_expression(Gtk.PropertyExpression.new(Gtk.StringObject, None, "string"))
        current = self.setting("function", "")
        if current in FUNCTIONS:
            function_row.set_selected(FUNCTIONS.index(current))
        elif not current:
            self.put("function", FUNCTIONS[0])

        def function_changed(row, _):
            item = row.get_selected_item()
            if item is not None:
                self.put("function", item.get_string())

        function_row.connect("notify::selected", function_changed)
        rows.append(function_row)

        # Inputs: (none), Preview, Output and obsMix's inputs (read now).
        state = read_state(self.base(), timeout=1.0)
        saved = str(self.setting("input", ""))
        choices = input_choices(state, saved)
        input_row = Adw.ComboRow(title="Input",
                                 subtitle="" if state else "obsMix not found at this address",
                                 model=Gtk.StringList.new([c[1] for c in choices]))
        input_row.set_enable_search(True)
        input_row.set_expression(Gtk.PropertyExpression.new(Gtk.StringObject, None, "string"))
        input_row.set_selected([c[0] for c in choices].index(saved) if saved in [c[0] for c in choices] else 0)

        def input_changed(row, _):
            index = row.get_selected()
            if 0 <= index < len(choices):
                self.put("input", choices[index][0])
                self.shown = None

        input_row.connect("notify::selected", input_changed)
        rows.append(input_row)

        value_row = Adw.EntryRow(title="Value (bus letter, volume 0-100, text...)")
        value_row.set_text(str(self.setting("value", "")))
        value_row.connect("changed", lambda row: self.put("value", row.get_text()))
        rows.append(value_row)

        tally_row = Adw.SwitchRow(title="Tally", subtitle="red on air, green in Preview")
        tally_row.set_active(bool(self.setting("tally", True)))

        def tally_changed(row, _):
            self.put("tally", row.get_active())
            self.shown = None
            if not row.get_active():
                self.set_background_color(NONE)

        tally_row.connect("notify::active", tally_changed)
        rows.append(tally_row)

        address_row = Adw.EntryRow(title="obsMix address (host:port)")
        address_row.set_text(str(self.setting("address", DEFAULT_ADDRESS)))
        address_row.connect("changed", lambda row: self.put("address", row.get_text()))
        rows.append(address_row)
        return rows


class ShortcutAction(KeyAction):
    """The key only reports its presses; obsMix decides what it does (Shortcuts > Add > Stream Deck > Find)
    and what it shows (title, tally)."""

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.shown = None

    def setting(self, name, default=""):
        return self.get_settings().get(name, default)

    def put(self, name, value):
        s = self.get_settings()
        s[name] = value
        self.set_settings(s)

    def base(self):
        return api_base(self.setting("address", DEFAULT_ADDRESS))

    def where(self):
        """Its id in obsMix (<deck serial>:<column>,<row>) and the name the operator reads ("Key 5 (Stream Deck MK.2)").
        Worked out once: the serial number is read from the device itself (USB), not to be asked every 300 ms."""
        if getattr(self, "place", None):
            return self.place
        column, row = getattr(self.input_ident, "coords", (0, 0))
        deck = self.deck_controller.deck
        try:
            serial = deck.get_serial_number()
            name = deck.deck_type()
            _, columns = deck.key_layout()
        except Exception:
            serial, name, columns = "deck", "Stream Deck", 5
        self.place = (f"{serial}:{column},{row}", f"Key {row * columns + column + 1} ({name})")
        log.info(f"obsMix Shortcut: {self.place[1]} is {self.place[0]}")
        return self.place

    def on_ready(self):
        self.shown = None
        self.place = None
        self.where()
        TALLY.add(self)

    def on_remove(self):
        TALLY.remove(self)

    def on_removed_from_cache(self):
        TALLY.remove(self)

    # The other key events: nothing (StreamController 1.5 passes them a data argument).
    def on_key_short_up(self, *args):
        pass

    def on_key_hold_start(self, *args):
        pass

    def on_key_hold_stop(self, *args):
        pass

    # Pressed and let go: obsMix runs the key's "Pressed" and "Released" shortcuts (Shortcuts > When).
    def on_key_down(self, *args):
        self.send(False)

    def on_key_up(self, *args):
        self.send(True)

    def send(self, released):
        key, label = self.where()
        base = self.base()

        def go():
            deck = read_deck(base, key, label, released=released)
            if deck is None:
                log.warning(f"obsMix Shortcut: {base} did not answer ({label})")
                self.show_error(duration=1)
            else:
                self.show_deck(deck)

        threading.Thread(target=go, daemon=True).start()

    def show_deck(self, deck):
        key, _ = self.where()
        k = (deck or {}).get("keys", {}).get(key) or {}
        # With "Key shows: the input's live picture" obsMix sends a JPEG (tally drawn as its border).
        picture = k.get("pictureId", "")
        shown = (k.get("title", ""), k.get("tally", ""), picture)
        if shown == self.shown:
            return
        had_picture = bool(self.shown and self.shown[2])
        self.shown = shown
        self.set_center_label(shown[0], font_size=11)
        if picture:
            try:
                import base64
                import io
                from PIL import Image
                image = Image.open(io.BytesIO(base64.b64decode(k.get("picture", "")))).convert("RGB")
                self.set_media(image=image, size=1)
                self.set_background_color(NONE)
                return
            except Exception as e:
                log.debug(f"obsMix picture: {e}")
        elif had_picture:
            self.set_media(image=None)
        tally = shown[1]
        self.set_background_color(RED if tally == "program" else GREEN if tally == "preview" else NONE)

    def get_config_rows(self):
        key, label = self.where()
        info = Adw.ActionRow(title=label, subtitle="In obsMix: Shortcuts > Add > Stream Deck > Find, then press this key")
        address_row = Adw.EntryRow(title="obsMix address (host:port)")
        address_row.set_text(str(self.setting("address", DEFAULT_ADDRESS)))

        def address_changed(row):
            self.put("address", row.get_text())
            self.shown = None

        address_row.connect("changed", address_changed)
        return [info, address_row]


class PushToTalkAction(KeyAction):
    """Hold to talk: the input's sound on while the key is held, off when it is let go. The key shows
    obsMix's own state of that sound (a microphone, red while on)."""

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.shown = None

    def setting(self, name, default=""):
        return self.get_settings().get(name, default)

    def put(self, name, value):
        s = self.get_settings()
        s[name] = value
        self.set_settings(s)

    def base(self):
        return api_base(self.setting("address", DEFAULT_ADDRESS))

    def wants_tally(self):
        return bool(str(self.setting("input", "")).strip())

    def on_ready(self):
        self.shown = None
        self.set_media(image=microphone(False))
        TALLY.add(self)

    def on_remove(self):
        TALLY.remove(self)

    def on_removed_from_cache(self):
        TALLY.remove(self)

    def send(self, function):
        inp = str(self.setting("input", "")).strip()
        if not inp:
            self.show_error(duration=1)
            return
        params = {"Function": function, "Input": inp}
        threading.Thread(target=lambda: run_api(self.base(), params) or self.show_error(duration=1), daemon=True).start()

    # The other key events: nothing (StreamController 1.5 passes them a data argument).
    def on_key_short_up(self, *args):
        pass

    def on_key_hold_start(self, *args):
        pass

    def on_key_hold_stop(self, *args):
        pass

    def on_key_down(self, *args):
        self.held_at = time.time()
        self.show_live(True)  # at once; obsMix's state confirms it a moment later
        self.send("AudioOn")

    def on_key_up(self, *args):
        self.held_at = time.time()
        self.show_live(False)
        self.send("AudioOff")

    def show_live(self, live):
        if live == self.shown:
            return
        self.shown = live
        self.set_media(image=microphone(live))
        self.set_background_color(RED if live else NONE)

    def show_tally(self, state):
        # Right after a press or release the key shows what was asked; obsMix confirms it a moment later.
        if time.time() - getattr(self, "held_at", 0) < 0.6:
            return
        i = find_input(state, self.setting("input", ""))
        if i is not None:
            self.show_live(not i["muted"])

    def get_config_rows(self):
        state = read_state(self.base(), timeout=1.0)
        saved = str(self.setting("input", ""))
        choices = input_choices(state, saved, with_special=False)
        if not choices:
            choices = [("", "(obsMix not found)")]
        input_row = Adw.ComboRow(title="Microphone (input)",
                                 subtitle="hold the key: sound on; let go: off",
                                 model=Gtk.StringList.new([c[1] for c in choices]))
        input_row.set_enable_search(True)
        input_row.set_expression(Gtk.PropertyExpression.new(Gtk.StringObject, None, "string"))
        values = [c[0] for c in choices]
        input_row.set_selected(values.index(saved) if saved in values else 0)
        if saved not in values and values[0]:
            self.put("input", values[0])

        def input_changed(row, _):
            index = row.get_selected()
            if 0 <= index < len(choices):
                self.put("input", choices[index][0])
                self.shown = None

        input_row.connect("notify::selected", input_changed)
        address_row = Adw.EntryRow(title="obsMix address (host:port)")
        address_row.set_text(str(self.setting("address", DEFAULT_ADDRESS)))
        address_row.connect("changed", lambda row: self.put("address", row.get_text()))
        return [input_row, address_row]


class ObsMixPlugin(PluginBase):
    def __init__(self):
        super().__init__(use_legacy_locale=False)
        self.function_holder = ActionHolder(
            plugin_base=self,
            action_base=FunctionAction,
            action_id_suffix="Function",
            action_name="obsMix Function",
            action_support={
                Input.Key: ActionInputSupport.SUPPORTED,
                Input.Dial: ActionInputSupport.UNSUPPORTED,
                Input.Touchscreen: ActionInputSupport.UNSUPPORTED,
            },
        )
        self.add_action_holder(self.function_holder)
        self.shortcut_holder = ActionHolder(
            plugin_base=self,
            action_base=ShortcutAction,
            action_id_suffix="Shortcut",
            action_name="obsMix Shortcut",
            action_support={
                Input.Key: ActionInputSupport.SUPPORTED,
                Input.Dial: ActionInputSupport.UNSUPPORTED,
                Input.Touchscreen: ActionInputSupport.UNSUPPORTED,
            },
        )
        self.add_action_holder(self.shortcut_holder)
        self.talk_holder = ActionHolder(
            plugin_base=self,
            action_base=PushToTalkAction,
            action_id_suffix="PushToTalk",
            action_name="obsMix Push to Talk",
            action_support={
                Input.Key: ActionInputSupport.SUPPORTED,
                Input.Dial: ActionInputSupport.UNSUPPORTED,
                Input.Touchscreen: ActionInputSupport.UNSUPPORTED,
            },
        )
        self.add_action_holder(self.talk_holder)
        self.register()
