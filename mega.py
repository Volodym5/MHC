import sys, os, json, urllib.request, zipfile, io, base64, re, time, tempfile
from pathlib import Path

# ── source: works both as .py and as a PyInstaller exe ───────────────────────
# To bundle: pyinstaller --add-data "mega.py;." mega.py
def _load_source() -> str:
    # When frozen by PyInstaller, files added via --add-data land in sys._MEIPASS
    if getattr(sys, "frozen", False):
        src = Path(sys._MEIPASS) / Path(__file__).name  # type: ignore[attr-defined]
    else:
        src = Path(__file__)
    try:
        return src.read_text(encoding="utf-8")
    except Exception:
        return "# source not available"
_SOURCE_CODE = _load_source()


# ═══════════════════════════════════════════════════════════════════════════════
#  GD FOLDER FINDER
# ═══════════════════════════════════════════════════════════════════════════════
_GD_NAMES = {"geometry dash", "geometry_dash", "geometry-dash", "geometrydash", "gd"}

def _is_gd_folder(p: Path) -> bool:
    """Return True if p looks like a GD install (has the exe or geode/mods)."""
    name = p.name.lower().replace(" ", "").replace("-", "").replace("_", "")
    clean = name  # already stripped
    # match any known alias (also strip non-alpha for robustness)
    aliases = {"geometrydash", "gd"}
    if clean not in aliases:
        return False
    # must contain the exe or at least be a real dir
    return p.is_dir() and (
        any(p.glob("GeometryDash.exe")) or
        any(p.glob("GeometryDash")) or
        (p / "geode").is_dir() or
        (p / "Resources").is_dir()
    )

def _find_gd_folder() -> str:
    """
    Search order:
      1. Steam libraryfolders.vdf → steamapps/common
      2. All drive roots → walk up to 4 levels for known GD folder names
      3. Fallback: directory containing the exe / script
    Returns the mods output path (geode/mods) if geode exists, else the GD root.
    """
    import string

    def _check(p: Path):
        if not p.is_dir():
            return None
        # prefer geode/mods subfolder
        mods = p / "geode" / "mods"
        return str(mods) if mods.is_dir() else str(p)

    # ── 1. Steam ──────────────────────────────────────────────────────────────
    steam_roots = []
    localappdata = os.getenv("LOCALAPPDATA", "")
    appdata      = os.getenv("APPDATA", "")
    programfiles = os.getenv("ProgramFiles(x86)", os.getenv("ProgramFiles", ""))
    for base in [
        Path(localappdata) / "Steam",
        Path(appdata) / "Steam",
        Path(programfiles) / "Steam",
        Path("C:/Program Files (x86)/Steam"),
        Path("C:/Program Files/Steam"),
    ]:
        vdf = base / "steamapps" / "libraryfolders.vdf"
        if vdf.is_file():
            try:
                text = vdf.read_text(encoding="utf-8", errors="ignore")
                for m in re.finditer(r'"path"\s+"([^"]+)"', text):
                    steam_roots.append(Path(m.group(1).replace("\\\\", "\\")))
            except Exception:
                pass
            steam_roots.append(base)

    for root in steam_roots:
        common = root / "steamapps" / "common"
        if not common.is_dir():
            continue
        for child in common.iterdir():
            if child.is_dir():
                normalized = re.sub(r'[\s\-_]', '', child.name).lower()
                if normalized in {"geometrydash", "gd"}:
                    result = _check(child)
                    if result:
                        return result

    # ── 2. Drive scan ─────────────────────────────────────────────────────────
    drives = []
    for letter in string.ascii_uppercase:
        d = Path(f"{letter}:/")
        if d.exists():
            drives.append(d)

    scan_dirs = [
        "Program Files", "Program Files (x86)",
        "Games", "SteamLibrary", "Steam",
        "SteamGames", "steamapps",
    ]

    def _walk(root: Path, depth: int):
        if depth == 0:
            return None
        try:
            for child in root.iterdir():
                if not child.is_dir():
                    continue
                normalized = re.sub(r'[\s\-_]', '', child.name).lower()
                if normalized in {"geometrydash", "gd"}:
                    result = _check(child)
                    if result:
                        return result
                if depth > 1 and child.name in scan_dirs:
                    result = _walk(child, depth - 1)
                    if result:
                        return result
        except PermissionError:
            pass
        return None

    for drive in drives:
        result = _walk(drive, 4)
        if result:
            return result

    # ── 3. Fallback: exe/script directory ────────────────────────────────────
    if getattr(sys, "frozen", False):
        return str(Path(sys.executable).parent)
    return str(Path(__file__).parent)


# ═══════════════════════════════════════════════════════════════════════════════
#  UPDATE CHECKER
# ═══════════════════════════════════════════════════════════════════════════════
APP_VERSION  = "v2"   # current build tag — bump when releasing
GITHUB_API   = "https://api.github.com/repos/Volodym5/YTGUEIyuiigHRtjrffhuf894tr3wTRE/releases/latest"

def _check_for_update() -> tuple[bool, str, str]:
    """
    Returns (update_available, tag_name, download_url).
    Compares APP_VERSION against the latest GitHub release tag.
    """
    try:
        req = urllib.request.Request(
            GITHUB_API,
            headers={"User-Agent": "MHC", "Accept": "application/vnd.github+json"}
        )
        with urllib.request.urlopen(req, timeout=10) as r:
            data = json.loads(r.read().decode())

        tag = data.get("tag_name", "")

        def _ver(s):
            return tuple(int(x) for x in re.findall(r'\d+', s))

        if _ver(tag) > _ver(APP_VERSION):
            # grab the first .exe asset's download URL
            dl_url = ""
            for asset in data.get("assets", []):
                if asset.get("name", "").endswith(".exe"):
                    dl_url = asset["browser_download_url"]
                    break
            return True, tag, dl_url

        return False, "", ""
    except Exception:
        return False, "", ""


# ── temp SVG factory ──────────────────────────────────────────────────────────
def _svg(b: bytes) -> str:
    f = tempfile.NamedTemporaryFile(suffix=".svg", delete=False)
    f.write(b); f.close()
    return f.name.replace("\\", "/")

ICO_CHECK = _svg(b"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16">
  <polyline points="2.5,8.5 6,12 13.5,4" fill="none" stroke="#ffffff"
    stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>
</svg>""")

ICO_FOLDER = _svg(b"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20">
  <path fill="#888888" d="M2 5.5A1.5 1.5 0 0 1 3.5 4h4.086a1.5 1.5 0 0 1
    1.06.44l.915.914H16.5A1.5 1.5 0 0 1 18 6.854V15.5A1.5 1.5 0 0 1 16.5
    17h-13A1.5 1.5 0 0 1 2 15.5V5.5Z"/>
</svg>""")

ICO_GEAR = _svg(b"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20">
  <path fill="#888888" fill-rule="evenodd" d="M8.26 2a.75.75 0 0 0-.73.6l-.28
    1.4a5.98 5.98 0 0 0-1.18.68l-1.36-.45a.75.75 0 0 0-.9.34L2.57 6.43a.75.75
    0 0 0 .17.95l1.1.9a6.1 6.1 0 0 0 0 1.44l-1.1.9a.75.75 0 0 0-.17.95l1.24
    2.14a.75.75 0 0 0 .9.35l1.36-.46c.37.26.76.49 1.18.68l.28 1.4a.75.75 0 0
    0 .73.6h2.48a.75.75 0 0 0 .73-.6l.28-1.4c.42-.19.81-.42 1.18-.68l1.36.46a
    .75.75 0 0 0 .9-.35l1.24-2.14a.75.75 0 0 0-.17-.95l-1.1-.9c.04-.24.06-.48
    .06-.72s-.02-.48-.06-.72l1.1-.9a.75.75 0 0 0 .17-.95l-1.24-2.14a.75.75 0 0
    0-.9-.34l-1.36.45a5.98 5.98 0 0 0-1.18-.68l-.28-1.4A.75.75 0 0 0 10.74
    2H8.26ZM10 7.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5Z"/>
</svg>""")

from PySide6.QtWidgets import (
    QApplication, QMainWindow, QVBoxLayout, QHBoxLayout, QWidget, QLabel,
    QComboBox, QPushButton, QProgressBar, QTextEdit, QMessageBox, QFileDialog,
    QLineEdit, QDialog, QDialogButtonBox, QGridLayout, QCheckBox, QFrame,
    QListView, QStyledItemDelegate, QStyle, QSizePolicy, QButtonGroup, QScrollArea
)
from PySide6.QtCore import Qt, Signal, QObject, Slot, QThread, QTimer, QSize, QRect, QPoint
from PySide6.QtGui  import (QFont, QColor, QIcon, QPainter, QBrush, QPen,
                             QPalette, QLinearGradient, QPolygon)
try:
    from PySide6.QtWidgets import QGraphicsDropShadowEffect
    HAS_SHADOW = True
except ImportError:
    HAS_SHADOW = False


# ═══════════════════════════════════════════════════════════════════════════════
#  PALETTE  — pure black / white / grey
# ═══════════════════════════════════════════════════════════════════════════════
BG       = "#0a0a0a"   # near-black background
SURFACE  = "#111111"   # header / status bar
BORDER   = "#222222"   # default border
BORDER_A = "#444444"   # active / hover border
BORDER_F = "#ffffff"   # focused border (white)

TXT_HI   = "#ffffff"   # primary text — white
TXT_MID  = "#888888"   # secondary text — mid grey
TXT_LO   = "#444444"   # dim / disabled
TXT_HINT = "#333333"   # placeholder

LOG_OK   = "#aaaaaa"
LOG_ERR  = "#ffffff"
LOG_WARN = "#888888"
LOG_SKIP = "#444444"
LOG_INFO = "#555555"

def qc(h): return QColor(h)

# ═══════════════════════════════════════════════════════════════════════════════
#  THEMES
# ═══════════════════════════════════════════════════════════════════════════════
THEMES = {
    "Void": {
        "BG": "#0a0a0a", "SURFACE": "#111111",
        "BORDER": "#222222", "BORDER_A": "#444444", "BORDER_F": "#ffffff",
        "TXT_HI": "#ffffff", "TXT_MID": "#888888", "TXT_LO": "#444444", "TXT_HINT": "#333333",
    },
    "Slate": {
        "BG": "#0d1117", "SURFACE": "#161b22",
        "BORDER": "#21262d", "BORDER_A": "#30363d", "BORDER_F": "#58a6ff",
        "TXT_HI": "#e6edf3", "TXT_MID": "#7d8590", "TXT_LO": "#3d444d", "TXT_HINT": "#2d333b",
    },
    "Ash": {
        "BG": "#1a1a1a", "SURFACE": "#242424",
        "BORDER": "#333333", "BORDER_A": "#555555", "BORDER_F": "#cccccc",
        "TXT_HI": "#eeeeee", "TXT_MID": "#888888", "TXT_LO": "#444444", "TXT_HINT": "#3a3a3a",
    },
    "Crimson": {
        "BG": "#0f0a0a", "SURFACE": "#1a0d0d",
        "BORDER": "#2d1515", "BORDER_A": "#6b2424", "BORDER_F": "#ff4444",
        "TXT_HI": "#ffdddd", "TXT_MID": "#aa7777", "TXT_LO": "#4d2222", "TXT_HINT": "#3a1a1a",
    },
    "Emerald": {
        "BG": "#080f0a", "SURFACE": "#0d1a10",
        "BORDER": "#1a2e1d", "BORDER_A": "#2a5c30", "BORDER_F": "#33cc55",
        "TXT_HI": "#ccffdd", "TXT_MID": "#6aaa7a", "TXT_LO": "#2a4d30", "TXT_HINT": "#1a2e1d",
    },
    "Amber": {
        "BG": "#0f0d08", "SURFACE": "#1a1508",
        "BORDER": "#2e2510", "BORDER_A": "#5c4a10", "BORDER_F": "#ffcc00",
        "TXT_HI": "#fff5cc", "TXT_MID": "#aa9944", "TXT_LO": "#4d3d10", "TXT_HINT": "#2e2510",
    },
    "Cobalt": {
        "BG": "#080a12", "SURFACE": "#0d1020",
        "BORDER": "#181d35", "BORDER_A": "#2a3566", "BORDER_F": "#4488ff",
        "TXT_HI": "#ccd8ff", "TXT_MID": "#6677bb", "TXT_LO": "#252d55", "TXT_HINT": "#181d35",
    },
    "Rose": {
        "BG": "#0f080d", "SURFACE": "#1a0d16",
        "BORDER": "#2d1525", "BORDER_A": "#66245a", "BORDER_F": "#ff66cc",
        "TXT_HI": "#ffd6f5", "TXT_MID": "#aa6699", "TXT_LO": "#4d2244", "TXT_HINT": "#2d1525",
    },
}

_CURRENT_THEME = "Void"

def apply_theme(name: str):
    """Update all palette globals in-place from the chosen theme dict."""
    global BG, SURFACE, BORDER, BORDER_A, BORDER_F
    global TXT_HI, TXT_MID, TXT_LO, TXT_HINT, _CURRENT_THEME
    t = THEMES.get(name, THEMES["Void"])
    BG       = t["BG"];      SURFACE  = t["SURFACE"]
    BORDER   = t["BORDER"];  BORDER_A = t["BORDER_A"];  BORDER_F = t["BORDER_F"]
    TXT_HI   = t["TXT_HI"];  TXT_MID  = t["TXT_MID"]
    TXT_LO   = t["TXT_LO"];  TXT_HINT = t["TXT_HINT"]
    _CURRENT_THEME = name


# ═══════════════════════════════════════════════════════════════════════════════
#  COMBO DELEGATE  — b/w
# ═══════════════════════════════════════════════════════════════════════════════
class BWDelegate(QStyledItemDelegate):
    def paint(self, painter, option, index):
        painter.save()
        sel   = bool(option.state & QStyle.State_Selected)
        hover = bool(option.state & QStyle.State_MouseOver)
        r     = option.rect

        if sel:
            painter.fillRect(r, QBrush(qc("#ffffff")))
            fg = qc("#000000")
        elif hover:
            painter.fillRect(r, QBrush(qc("#1a1a1a")))
            fg = qc(TXT_HI)
        else:
            painter.fillRect(r, QBrush(qc(BG)))
            fg = qc(TXT_MID)

        painter.setPen(QPen(fg))
        painter.setFont(QFont("Consolas", 11))
        painter.drawText(r.adjusted(14, 0, -8, 0),
                         Qt.AlignVCenter | Qt.AlignLeft, index.data())
        painter.restore()

    def sizeHint(self, option, index):
        return QSize(super().sizeHint(option, index).width(), 32)


# ═══════════════════════════════════════════════════════════════════════════════
#  COMBO BOX
# ═══════════════════════════════════════════════════════════════════════════════
class BWCombo(QComboBox):
    def __init__(self, parent=None):
        super().__init__(parent)
        view = QListView()
        view.setMouseTracking(True)
        view.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
        self.setView(view)
        self.setItemDelegate(BWDelegate(self))
        self._hovered = False
        self.setMouseTracking(True)

    def enterEvent(self, e): self._hovered = True;  self.update()
    def leaveEvent(self, e): self._hovered = False; self.update()

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        r = self.rect().adjusted(0, 0, -1, -1)

        # fill
        p.setPen(Qt.NoPen)
        p.setBrush(QBrush(qc(BG)))
        p.drawRoundedRect(r, 4, 4)

        # border
        p.setBrush(Qt.NoBrush)
        if not self.isEnabled():
            p.setPen(QPen(qc(BORDER), 1))
        elif self._hovered:
            p.setPen(QPen(qc(BORDER_A), 1))
        else:
            p.setPen(QPen(qc(BORDER), 1))
        p.drawRoundedRect(r, 4, 4)

        # text
        col = TXT_HI if self.isEnabled() else TXT_LO
        p.setPen(QPen(qc(col)))
        p.setFont(QFont("Consolas", 12))
        p.drawText(r.adjusted(12, 0, -30, 0),
                   Qt.AlignVCenter | Qt.AlignLeft, self.currentText())

        # chevron
        if self.isEnabled():
            cx = r.right() - 16
            cy = r.center().y() + 1
            p.setPen(Qt.NoPen)
            p.setBrush(QBrush(qc(TXT_MID)))
            p.drawPolygon(QPolygon([
                QPoint(cx - 4, cy - 2),
                QPoint(cx + 4, cy - 2),
                QPoint(cx,     cy + 3),
            ]))
        p.end()


# ═══════════════════════════════════════════════════════════════════════════════
#  RUN BUTTON
# ═══════════════════════════════════════════════════════════════════════════════
class RunButton(QPushButton):
    def __init__(self, parent=None):
        super().__init__(parent)
        self._hovered = False
        self.setMouseTracking(True)

    def enterEvent(self, e):
        self._hovered = True
        if HAS_SHADOW and self.graphicsEffect():
            self.graphicsEffect().setBlurRadius(22)
            self.graphicsEffect().setColor(QColor(255, 255, 255, 110))
        self.update()

    def leaveEvent(self, e):
        self._hovered = False
        if HAS_SHADOW and self.graphicsEffect():
            self.graphicsEffect().setBlurRadius(0)
            self.graphicsEffect().setColor(QColor(255, 255, 255, 0))
        self.update()

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        r = self.rect().adjusted(1, 1, -1, -1)

        if not self.isEnabled():
            p.setPen(Qt.NoPen)
            p.setBrush(QBrush(qc(SURFACE)))
            p.drawRoundedRect(r, 4, 4)
            p.setPen(QPen(qc(BORDER)))
            p.setBrush(Qt.NoBrush)
            p.drawRoundedRect(r, 4, 4)
            p.setPen(QPen(qc(TXT_LO)))
            f = QFont("Consolas", 11, QFont.Bold)
            f.setLetterSpacing(QFont.AbsoluteSpacing, 2)
            p.setFont(f)
            p.drawText(r, Qt.AlignCenter, self.text())
            p.end(); return

        # solid white fill on hover, white outline when idle
        if self._hovered:
            p.setPen(Qt.NoPen)
            p.setBrush(QBrush(qc("#ffffff")))
            p.drawRoundedRect(r, 4, 4)
            p.setPen(QPen(qc("#000000")))
        else:
            p.setPen(Qt.NoPen)
            p.setBrush(QBrush(qc(BG)))
            p.drawRoundedRect(r, 4, 4)
            p.setPen(QPen(qc(TXT_HI), 1))
            p.setBrush(Qt.NoBrush)
            p.drawRoundedRect(r, 4, 4)
            p.setPen(QPen(qc(TXT_HI)))

        f = QFont("Consolas", 11, QFont.Bold)
        f.setLetterSpacing(QFont.AbsoluteSpacing, 2)
        p.setFont(f)
        p.drawText(r, Qt.AlignCenter, self.text())
        p.end()


# ═══════════════════════════════════════════════════════════════════════════════
#  SOURCE VIEWER DIALOG
# ═══════════════════════════════════════════════════════════════════════════════
class SourceDialog(QDialog):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.setWindowTitle("Source")
        self.setFixedSize(620, 500)
        self.setStyleSheet(f"""
            QDialog {{
                background: {BG};
                border: 1px solid {BORDER_A};
            }}
            QTextEdit {{
                background: {BG};
                color: {TXT_MID};
                border: none;
                font-family: Consolas;
                font-size: 11px;
                selection-background-color: {BORDER_A};
                selection-color: {TXT_HI};
            }}
            QScrollBar:vertical {{
                background: {BG}; width: 4px; border: none;
            }}
            QScrollBar::handle:vertical {{
                background: {BORDER_A}; border-radius: 2px; min-height: 20px;
            }}
            QScrollBar::handle:vertical:hover {{ background: {TXT_MID}; }}
            QScrollBar::add-line:vertical,
            QScrollBar::sub-line:vertical {{ height: 0; }}
            QScrollBar:horizontal {{
                background: {BG}; height: 4px; border: none;
            }}
            QScrollBar::handle:horizontal {{
                background: {BORDER_A}; border-radius: 2px;
            }}
            QScrollBar::add-line:horizontal,
            QScrollBar::sub-line:horizontal {{ width: 0; }}
        """)

        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(0)

        # ── top bar ───────────────────────────────────────────────────────────
        topbar = QWidget()
        topbar.setFixedHeight(38)
        topbar.setStyleSheet(
            f"background: {SURFACE}; border-bottom: 1px solid {BORDER};")
        tb_l = QHBoxLayout(topbar)
        tb_l.setContentsMargins(14, 0, 14, 0)
        tb_l.setSpacing(8)

        file_lbl = QLabel(os.path.basename(__file__))
        file_lbl.setFont(QFont("Consolas", 9))
        file_lbl.setStyleSheet(
            f"color: {TXT_MID}; background: transparent; border: none;")
        tb_l.addWidget(file_lbl)
        tb_l.addStretch()

        self._copy_btn = QPushButton("COPY")
        self._copy_btn.setFixedSize(60, 24)
        self._copy_btn.setFont(QFont("Consolas", 9))
        self._copy_btn.setCursor(Qt.PointingHandCursor)
        self._copy_btn.setStyleSheet(f"""
            QPushButton {{
                background: {BG};
                color: {TXT_HI};
                border: 1px solid {BORDER_A};
                border-radius: 3px;
                font-family: Consolas;
                font-size: 9px;
                font-weight: bold;
                letter-spacing: 1px;
            }}
            QPushButton:hover {{
                background: {TXT_HI};
                color: #000000;
                border-color: {TXT_HI};
            }}
            QPushButton:focus {{ outline: none; }}
        """)
        self._copy_btn.clicked.connect(self._copy)
        if HAS_SHADOW:
            cs = QGraphicsDropShadowEffect()
            cs.setBlurRadius(0); cs.setOffset(0, 0)
            cs.setColor(QColor(255, 255, 255, 0))
            self._copy_btn.setGraphicsEffect(cs)
        self._copy_btn.installEventFilter(self)
        tb_l.addWidget(self._copy_btn)
        lay.addWidget(topbar)

        # ── code view ─────────────────────────────────────────────────────────
        self._editor = QTextEdit()
        self._editor.setReadOnly(True)
        self._editor.setLineWrapMode(QTextEdit.NoWrap)
        self._editor.setPlainText(_SOURCE_CODE)
        lay.addWidget(self._editor)

    def _copy(self):
        QApplication.clipboard().setText(self._editor.toPlainText())
        self._copy_btn.setText("COPIED")
        QTimer.singleShot(1500, lambda: self._copy_btn.setText("COPY"))

    def eventFilter(self, obj, event):
        from PySide6.QtCore import QEvent
        if HAS_SHADOW and isinstance(obj, QPushButton):
            if event.type() == QEvent.Enter:
                fx = obj.graphicsEffect()
                if fx:
                    fx.setBlurRadius(14)
                    fx.setColor(QColor(255, 255, 255, 100))
            elif event.type() == QEvent.Leave:
                fx = obj.graphicsEffect()
                if fx:
                    fx.setBlurRadius(0)
                    fx.setColor(QColor(255, 255, 255, 0))
        return super().eventFilter(obj, event)


# ═══════════════════════════════════════════════════════════════════════════════
#  SETTINGS DIALOG
# ═══════════════════════════════════════════════════════════════════════════════
class SettingsDialog(QDialog):
    theme_changed = Signal(str)   # emits theme name when applied

    def __init__(self, parent=None, current_url=""):
        super().__init__(parent)
        self.setWindowTitle("Settings")
        self.setFixedSize(420, 300)
        self._selected_theme = _CURRENT_THEME

        # ── shared stylesheet ─────────────────────────────────────────────────
        self.setStyleSheet(f"""
            QDialog, QWidget {{
                background: {BG}; color: {TXT_HI};
                font-family: Consolas; font-size: 11px;
            }}
            QLabel {{
                color: {TXT_MID}; font-size: 10px;
                letter-spacing: 1px; background: transparent; border: none;
            }}
            QLineEdit {{
                background: {BG}; color: {TXT_HI};
                border: 1px solid {BORDER}; border-radius: 3px;
                padding: 5px 9px; font-size: 11px;
            }}
            QLineEdit:focus {{ border-color: {BORDER_F}; }}
            QCheckBox {{
                color: {TXT_HI}; font-size: 11px; spacing: 8px;
            }}
            QCheckBox::indicator {{
                width: 13px; height: 13px;
                background: {BG}; border: 1px solid {BORDER_A}; border-radius: 2px;
            }}
            QCheckBox::indicator:hover   {{ border-color: {TXT_HI}; }}
            QCheckBox::indicator:checked {{
                background: {TXT_HI}; border-color: {TXT_HI};
                image: url("{ICO_CHECK}");
            }}
            QCheckBox:focus {{ outline: none; }}
            QPushButton {{
                background: {BG}; color: {TXT_HI};
                border: 1px solid {BORDER_A}; border-radius: 3px;
                padding: 4px 12px; font-size: 10px; font-weight: bold;
                letter-spacing: 1px; max-height: 24px; min-height: 24px;
            }}
            QPushButton:hover {{ background: {TXT_HI}; color: #000; border-color: {TXT_HI}; }}
            QPushButton:focus {{ outline: none; }}
        """)

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        # ── sidebar + content ─────────────────────────────────────────────────
        body = QWidget()
        body_l = QHBoxLayout(body)
        body_l.setContentsMargins(0, 0, 0, 0)
        body_l.setSpacing(0)

        # sidebar nav
        sidebar = QWidget()
        sidebar.setFixedWidth(90)
        sidebar.setStyleSheet(f"background: {SURFACE}; border-right: 1px solid {BORDER};")
        side_l = QVBoxLayout(sidebar)
        side_l.setContentsMargins(0, 12, 0, 12)
        side_l.setSpacing(2)

        self._pages = QWidget()
        self._stack_l = QVBoxLayout(self._pages)
        self._stack_l.setContentsMargins(18, 14, 18, 14)
        self._stack_l.setSpacing(0)

        self._nav_btns = []
        self._page_widgets = []
        pages_data = [("GENERAL", self._make_general(current_url)),
                      ("THEME",   self._make_theme()),
                      ("ABOUT",   self._make_about())]
        for i, (label, page) in enumerate(pages_data):
            btn = QPushButton(label)
            btn.setFixedHeight(28)
            btn.setCheckable(False)
            btn.setCursor(Qt.PointingHandCursor)
            btn.setStyleSheet(f"""
                QPushButton {{
                    background: transparent; color: {TXT_LO};
                    border: none; border-radius: 0;
                    font-size: 9px; font-weight: bold; letter-spacing: 2px;
                    text-align: left; padding: 0 0 0 14px;
                    max-height: 28px; min-height: 28px;
                }}
                QPushButton:hover {{ color: {TXT_MID}; background: transparent; }}
            """)
            btn.clicked.connect(lambda _, idx=i: self._switch(idx))
            side_l.addWidget(btn)
            self._nav_btns.append(btn)
            page.setVisible(i == 0)
            self._stack_l.addWidget(page)
            self._page_widgets.append(page)

        side_l.addStretch()
        body_l.addWidget(sidebar)
        body_l.addWidget(self._pages, 1)
        root.addWidget(body, 1)

        # ── bottom bar ────────────────────────────────────────────────────────
        bar = QWidget()
        bar.setFixedHeight(42)
        bar.setStyleSheet(f"background: {SURFACE}; border-top: 1px solid {BORDER};")
        bar_l = QHBoxLayout(bar)
        bar_l.setContentsMargins(14, 0, 14, 0)
        bar_l.setSpacing(8)

        src_btn = QPushButton("SOURCE")
        src_btn.setCursor(Qt.PointingHandCursor)
        src_btn.clicked.connect(self._open_source)
        src_btn.installEventFilter(self)
        bar_l.addWidget(src_btn)
        bar_l.addStretch()

        cancel_btn = QPushButton("CANCEL")
        cancel_btn.setCursor(Qt.PointingHandCursor)
        cancel_btn.clicked.connect(self.reject)
        cancel_btn.installEventFilter(self)
        bar_l.addWidget(cancel_btn)

        ok_btn = QPushButton("OK")
        ok_btn.setCursor(Qt.PointingHandCursor)
        ok_btn.clicked.connect(self.accept)
        ok_btn.installEventFilter(self)
        bar_l.addWidget(ok_btn)

        root.addWidget(bar)
        self._switch(0)

    # ── page builders ─────────────────────────────────────────────────────────
    def _make_general(self, current_url):
        w = QWidget()
        l = QVBoxLayout(w)
        l.setContentsMargins(0, 0, 0, 0)
        l.setSpacing(10)

        url_lbl = QLabel("API BASE URL")
        l.addWidget(url_lbl)
        self.url_edit = QLineEdit(current_url)
        self.url_edit.setPlaceholderText("https://absolllute.com/api/mega_hack/v9/install.json")
        l.addWidget(self.url_edit)

        l.addSpacing(4)
        self.download_only = QCheckBox("Download only  (keep original, skip patching)")
        l.addWidget(self.download_only)

        l.addStretch()
        return w

    def _make_theme(self):
        w = QWidget()
        l = QVBoxLayout(w)
        l.setContentsMargins(0, 0, 0, 0)
        l.setSpacing(8)

        lbl = QLabel("COLOR THEME")
        l.addWidget(lbl)

        grid = QWidget()
        grid_l = QGridLayout(grid)
        grid_l.setContentsMargins(0, 0, 0, 0)
        grid_l.setSpacing(6)

        self._theme_btns = {}
        names = list(THEMES.keys())
        for i, name in enumerate(names):
            t = THEMES[name]
            btn = QPushButton(name)
            btn.setFixedHeight(28)
            btn.setCursor(Qt.PointingHandCursor)
            is_sel = (name == self._selected_theme)
            btn.setStyleSheet(self._theme_btn_style(t, is_sel))
            btn.clicked.connect(lambda _, n=name: self._pick_theme(n))
            self._theme_btns[name] = btn
            grid_l.addWidget(btn, i // 2, i % 2)

        l.addWidget(grid)
        l.addStretch()
        return w

    def _make_about(self):
        w = QWidget()
        l = QVBoxLayout(w)
        l.setContentsMargins(0, 0, 0, 0)
        l.setSpacing(6)

        def _row(label, val):
            lbl = QLabel(label)
            lbl.setStyleSheet(f"color: {TXT_LO}; font-size: 9px; letter-spacing: 2px; background: transparent; border: none;")
            val_lbl = QLabel(val)
            val_lbl.setStyleSheet(f"color: {TXT_HI}; font-size: 11px; background: transparent; border: none;")
            l.addWidget(lbl)
            l.addWidget(val_lbl)
            l.addSpacing(4)

        _row("VERSION", f"v{APP_VERSION}")
        _row("BUILD", "MHC")
        _row("REPO", "github.com/Volodym5/...")

        l.addStretch()
        return w

    def _theme_btn_style(self, t: dict, selected: bool) -> str:
        border = t["BORDER_F"] if selected else t["BORDER_A"]
        bg     = t["SURFACE"]  if selected else t["BG"]
        txt    = t["TXT_HI"]   if selected else t["TXT_MID"]
        return f"""
            QPushButton {{
                background: {bg}; color: {txt};
                border: 1px solid {border}; border-radius: 3px;
                font-family: Consolas; font-size: 10px; font-weight: bold;
                letter-spacing: 1px; max-height: 28px; min-height: 28px;
            }}
            QPushButton:hover {{
                background: {t["SURFACE"]}; color: {t["TXT_HI"]};
                border-color: {t["BORDER_F"]};
            }}
        """

    def _pick_theme(self, name: str):
        self._selected_theme = name
        for n, btn in self._theme_btns.items():
            btn.setStyleSheet(self._theme_btn_style(THEMES[n], n == name))
        apply_theme(name)
        self.theme_changed.emit(name)

    # ── nav ───────────────────────────────────────────────────────────────────
    def _switch(self, idx: int):
        for i, (btn, page) in enumerate(zip(self._nav_btns, self._page_widgets)):
            active = (i == idx)
            page.setVisible(active)
            btn.setStyleSheet(btn.styleSheet().replace(
                f"color: {TXT_HI if not active else TXT_LO}",
                f"color: {TXT_HI if active else TXT_LO}"
            ))
            # simpler: just rebuild
            col = TXT_HI if active else TXT_LO
            btn.setStyleSheet(f"""
                QPushButton {{
                    background: {"rgba(255,255,255,0.04)" if active else "transparent"};
                    color: {col};
                    border: none; border-radius: 0;
                    font-size: 9px; font-weight: bold; letter-spacing: 2px;
                    text-align: left; padding: 0 0 0 14px;
                    max-height: 28px; min-height: 28px;
                    border-left: 2px solid {"#ffffff" if active else "transparent"};
                }}
                QPushButton:hover {{ color: {TXT_MID}; background: transparent; }}
            """)

    def _open_source(self):
        SourceDialog(self).exec()

    def eventFilter(self, obj, event):
        from PySide6.QtCore import QEvent
        if HAS_SHADOW and isinstance(obj, QPushButton):
            if event.type() == QEvent.Enter:
                s = QGraphicsDropShadowEffect()
                s.setBlurRadius(14); s.setOffset(0, 0)
                s.setColor(QColor(255, 255, 255, 80))
                obj.setGraphicsEffect(s)
            elif event.type() == QEvent.Leave:
                obj.setGraphicsEffect(None)
        return super().eventFilter(obj, event)

    def get_settings(self):
        return {"api_url":       self.url_edit.text().strip(),
                "download_only": self.download_only.isChecked(),
                "theme":         self._selected_theme}



# ═══════════════════════════════════════════════════════════════════════════════
#  WORKER  (logic unchanged)
# ═══════════════════════════════════════════════════════════════════════════════
class Worker(QObject):
    progress       = Signal(int, str)
    log            = Signal(str, str)
    finished       = Signal(bool, str)
    version_loaded = Signal(list, dict)
    update_available = Signal(str, str)  # tag, download_url

    def __init__(self):
        super().__init__()
        self.version_data  = {}
        self.versions      = []
        self.download_only = False
        self.api_url       = "https://absolllute.com/api/mega_hack/v9/install.json"
        self.gd_folder     = ""

    def detect_gd(self):
        """Run GD folder detection in worker thread."""
        self.log.emit("→ searching for GD install…", "INFO")
        found = _find_gd_folder()
        self.gd_folder = found
        self.log.emit(f"  GD folder: {found}", "INFO")
        # reuse version_loaded with empty lists just to signal detection done
        # Instead we'll emit a dedicated signal via a small trick: store result
        # and let MainWindow poll, OR emit log with a special prefix
        self.log.emit(f"__GD_FOUND__{found}", "INFO")

    def fetch_versions(self):
        try:
            self.log.emit("→ connecting to api…", "INFO")
            req = urllib.request.Request(
                self.api_url, headers={"User-Agent": "Mozilla/5.0"})
            with urllib.request.urlopen(req, timeout=30) as r:
                data = json.loads(r.read().decode())
            versions, vmap = [], {}
            try:
                for b in data["packages"][0]["bundles"]:
                    if b.get("geode", False):
                        n = b["name"]
                        versions.append(n)
                        vmap[n] = {"group": b["group"], "file": b["file"]}
            except Exception:
                self.log.emit("  unknown structure — fallback parse", "WARN")
                if isinstance(data, list):
                    for item in data:
                        if isinstance(item, dict) and "name" in item:
                            versions.append(item["name"])
                            vmap[item["name"]] = item
            versions.sort(reverse=True)
            self.versions     = versions
            self.version_data = vmap
            self.log.emit(f"✓ {len(versions)} versions indexed", "OK")
            self.version_loaded.emit(versions, vmap)
            # check for app update via GitHub releases
            has_update, tag, dl_url = _check_for_update()
            if has_update:
                self.update_available.emit(tag, dl_url)
        except Exception as e:
            self.log.emit(f"✗ {e}", "ERR")
            self.version_loaded.emit([], {})

    def crack(self, version_name, output_path):
        try:
            if version_name not in self.version_data:
                self.finished.emit(False, "Invalid version"); return
            v        = self.version_data[version_name]
            base_url = self.api_url.replace("install.json", "")
            url      = f"{base_url}files/{v['group']}/{v['file']}"
            self.log.emit(f"→ downloading {version_name}…", "INFO")
            self.progress.emit(5, "Downloading")
            req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
            with urllib.request.urlopen(req, timeout=60) as r:
                raw = r.read()
            self.log.emit(f"  {len(raw)/1024/1024:.2f} MB received", "INFO")
            if self.download_only:
                out = Path(output_path) / v["file"]
                out.write_bytes(raw)
                self.log.emit(f"✓ saved  {v['file']}", "OK")
            else:
                self.progress.emit(28, "Unpacking")
                self.log.emit("→ unpacking archive…", "INFO")
                out = Path(output_path) / "absolllute.hackmega.geode"
                with zipfile.ZipFile(io.BytesIO(raw), "r") as zin:
                    entries = zin.infolist()
                    with zipfile.ZipFile(out, "w") as zout:
                        for i, entry in enumerate(entries):
                            d = zin.read(entry.filename)
                            self.progress.emit(
                                int(28 + (i / len(entries)) * 42), "Patching")
                            if entry.filename == "absolllute.megahack.dll":
                                d = self._patch(d)
                            elif entry.filename == "mod.json":
                                try:
                                    m = json.loads(d)
                                    m["id"] = "absolllute.megahack"
                                    d = json.dumps(m, indent="\t").encode()
                                except Exception:
                                    pass
                            zout.writestr(entry, d)
                self.progress.emit(74, "Verifying")
                self.log.emit("→ verifying output…", "INFO")
                with zipfile.ZipFile(out, "r") as vf:
                    ok = "absolllute.megahack.dll" in vf.namelist()
                self.log.emit(
                    "✓ verification passed" if ok else "✗ verification FAILED",
                    "OK" if ok else "ERR")
                self.progress.emit(88, "License")
                self.log.emit("→ writing license…", "INFO")
                self._license()
            self.progress.emit(100, "Complete")
            mode = "downloaded" if self.download_only else "patched"
            self.log.emit(f"✓ {mode} successfully", "OK")
            self.log.emit(f"  {out}", "INFO")
            self.finished.emit(True, f"Operation completed.\n\nOutput:\n{out}")
        except Exception as e:
            self.log.emit(f"✗ {e}", "ERR")
            self.finished.emit(False, str(e))

    def _patch(self, data):
        specs = [
            (re.compile(rb'\x56\x57\x48\x83\xEC.\x48\x83\x79\x10\x40',
                        re.DOTALL | re.MULTILINE),
             b"\xb8\x01\x00\x00\x00\xc3", "id_check"),
            (re.compile(
                rb'\x55\x41\x56\x56\x57\x53\x48\x83\xEC.\x48\x8D\x6C\x24.'
                rb'\x48\xC7\x45.........\x0F\x84....\x4C\x89\xC7',
                re.DOTALL | re.MULTILINE),
             b"\xb8\x01\x00\x00\x00\xc3", "json_sig"),
            (re.compile(rb'(?<=.\x10\x00\x00\x00)\xE8....(?=\x48\x83\x7F)',
                        re.DOTALL | re.MULTILINE),
             b"\xb8\x00\x00\x00\x00", "key_bypass"),
            (re.compile(
                br'\x55\x41\x57\x41\x56\x56\x57\x53\x48\x81\xEC....'
                br'\x48\x8D\xAC\x24....\x48\xC7\x85........\x48\x89\xD7\x48\x89\xCB',
                re.DOTALL | re.MULTILINE),
             b"\xc3", "verify_bypass"),
        ]
        n = 0
        for pat, patch, name in specs:
            if pat.search(data):
                data = pat.sub(
                    lambda m, p=patch: p + m.group(0)[len(p):], data, 1)
                self.log.emit(f"  ✓ {name}", "OK"); n += 1
            else:
                self.log.emit(f"  · {name}  (no match)", "SKIP")
        self.log.emit(f"  {n}/4 patches applied", "INFO")
        return data

    def _license(self):
        try:
            base = Path(os.getenv("LOCALAPPDATA", "")) / "absolllute.megahack"
            base.mkdir(parents=True, exist_ok=True)
            rh  = lambda n: os.urandom(n // 2).hex().upper()
            tok = rh(32)
            pl  = json.dumps({
                "id": rh(64), "token": tok, "secret": rh(32),
                "timestamp": str(int(time.time())),
                "guid2": "0E841FA5BFE5CE8FC91EB11ADD1DCEF694045BEEAFCF521BF4341D3997C1C219"
            }, separators=(",", ":"))
            (base / "license").write_text(json.dumps({
                "data":  base64.b64encode(pl.encode()).decode(),
                "sig":   base64.b64encode(os.urandom(256)).decode(),
                "token": tok
            }, separators=(",", ":")))
            self.log.emit("✓ license written", "OK")
        except Exception as e:
            self.log.emit(f"  license: {e}", "WARN")


# ═══════════════════════════════════════════════════════════════════════════════
#  MAIN WINDOW
# ═══════════════════════════════════════════════════════════════════════════════
class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("Mega Hack  ·  Patcher")
        self.setFixedSize(400, 310)
        self.download_only = False
        self.api_url = "https://absolllute.com/api/mega_hack/v9/install.json"

        self.setStyleSheet(f"""
            QMainWindow, QWidget#root {{
                background: {BG};
            }}
            QLineEdit {{
                background: {BG};
                color: {TXT_HI};
                border: 1px solid {BORDER};
                border-radius: 3px;
                padding: 0 8px;
                font-family: Consolas;
                font-size: 11px;
                min-height: 28px;
                selection-background-color: {TXT_MID};
            }}
            QLineEdit:focus  {{ border-color: {BORDER_F}; }}
            QLineEdit:hover  {{ border-color: {BORDER_A}; }}
            QPushButton {{
                background: {BG};
                color: {TXT_MID};
                border: 1px solid {BORDER};
                border-radius: 3px;
                padding: 0 10px;
                font-family: Consolas;
                font-size: 11px;
                font-weight: bold;
                min-height: 28px;
            }}
            QPushButton:hover    {{ border-color: {BORDER_A}; color: {TXT_HI}; }}
            QPushButton:disabled {{ color: {TXT_LO}; border-color: {BORDER}; }}
            QPushButton:focus    {{ outline: none; }}
            QScrollBar:vertical {{
                background: {BG}; width: 4px; border: none;
            }}
            QScrollBar::handle:vertical {{
                background: {BORDER_A}; border-radius: 2px; min-height: 20px;
            }}
            QScrollBar::handle:vertical:hover {{ background: {TXT_MID}; }}
            QScrollBar::add-line:vertical,
            QScrollBar::sub-line:vertical {{ height: 0; }}
            QProgressBar {{
                background: {BORDER};
                border: none;
                border-radius: 1px;
                max-height: 2px;
            }}
            QProgressBar::chunk {{
                background: {TXT_HI};
                border-radius: 1px;
            }}
            QToolTip {{
                background: {SURFACE};
                color: {TXT_HI};
                border: 1px solid {BORDER_A};
                padding: 4px 8px;
                font-family: Consolas;
                font-size: 11px;
            }}
            QComboBox               {{ background: transparent; border: none; }}
            QComboBox::drop-down    {{ border: none; width: 0; }}
            QComboBox::down-arrow   {{ image: none; width: 0; height: 0; }}
            QComboBox QAbstractScrollArea {{
                background: {BG};
                border: 1px solid {BORDER_A};
                border-radius: 4px;
            }}
        """)

        root_w = QWidget(); root_w.setObjectName("root")
        self.setCentralWidget(root_w)
        vr = QVBoxLayout(root_w)
        vr.setContentsMargins(0, 0, 0, 0)
        vr.setSpacing(0)

        # ─────────────────────────────────────────────────────── HEADER ───────
        hdr = QWidget()
        hdr.setFixedHeight(44)
        hdr.setStyleSheet(
            f"background: {SURFACE}; border-bottom: 1px solid {BORDER};")
        hdr_l = QHBoxLayout(hdr)
        hdr_l.setContentsMargins(16, 0, 12, 0)
        hdr_l.setSpacing(0)

        title = QLabel("MEGA HACK")
        f_title = QFont("Consolas", 11, QFont.Bold)
        f_title.setLetterSpacing(QFont.AbsoluteSpacing, 2)
        title.setFont(f_title)
        title.setStyleSheet(
            f"color: {TXT_HI}; background: transparent; border: none;")

        sub = QLabel("  patcher")
        sub.setFont(QFont("Consolas", 9))
        sub.setStyleSheet(
            f"color: {TXT_LO}; background: transparent; border: none;")

        hdr_l.addWidget(title)
        hdr_l.addWidget(sub)
        hdr_l.addStretch()

        self._ver_lbl = QLabel()
        self._ver_lbl.setFont(QFont("Consolas", 8))
        self._ver_lbl.setStyleSheet(
            f"color: {TXT_MID}; background: transparent; border: none;")
        self._ver_lbl.setVisible(False)
        hdr_l.addWidget(self._ver_lbl)
        hdr_l.addSpacing(8)

        # update badge — hidden until update found
        self._update_btn = QPushButton("↑ UPDATE")
        self._update_btn.setFixedHeight(20)
        self._update_btn.setCursor(Qt.PointingHandCursor)
        self._update_btn.setVisible(False)
        self._update_btn.setToolTip("A new version is available — click to download")
        self._update_btn.setStyleSheet(f"""
            QPushButton {{
                background: transparent;
                color: {TXT_MID};
                border: 1px solid {BORDER_A};
                border-radius: 3px;
                padding: 0 7px;
                font-family: Consolas;
                font-size: 8px;
                font-weight: bold;
                letter-spacing: 1px;
                min-height: 0;
            }}
            QPushButton:hover {{
                background: {TXT_HI};
                color: #000000;
                border-color: {TXT_HI};
            }}
            QPushButton:focus {{ outline: none; }}
        """)
        self._update_btn.clicked.connect(self._do_update)
        hdr_l.addWidget(self._update_btn)
        hdr_l.addSpacing(8)

        self._gear = QPushButton()
        self._gear.setIcon(QIcon(ICO_GEAR))
        self._gear.setIconSize(QSize(13, 13))
        self._gear.setFixedSize(24, 24)
        self._gear.setToolTip("Settings")
        self._gear.setCursor(Qt.PointingHandCursor)
        self._gear.clicked.connect(self.open_settings)
        self._gear.setStyleSheet(f"""
            QPushButton {{
                background: transparent; border: none;
                border-radius: 4px; padding: 0; min-height: 0;
            }}
            QPushButton:hover {{ background: {BORDER}; }}
            QPushButton:focus {{ outline: none; }}
        """)
        if HAS_SHADOW:
            gear_idle = QGraphicsDropShadowEffect()
            gear_idle.setBlurRadius(0); gear_idle.setOffset(0, 0)
            gear_idle.setColor(QColor(255, 255, 255, 0))
            self._gear.setGraphicsEffect(gear_idle)
        self._gear.installEventFilter(self)
        hdr_l.addWidget(self._gear)
        vr.addWidget(hdr)

        # ──────────────────────────────────────────────────────── BODY ────────
        body = QWidget()
        body.setStyleSheet(f"background: {BG};")
        body_l = QVBoxLayout(body)
        body_l.setContentsMargins(18, 18, 18, 16)
        body_l.setSpacing(0)

        def field_label(text):
            w = QLabel(text)
            w.setFont(QFont("Consolas", 8))
            w.setStyleSheet(
                f"color: {TXT_MID}; background: transparent; border: none;"
                f" letter-spacing: 2px; margin-bottom: 4px;")
            return w

        # output folder
        body_l.addWidget(field_label("OUTPUT FOLDER"))
        row = QHBoxLayout(); row.setSpacing(5)
        self._folder = QLineEdit(os.getcwd())
        self._folder.setPlaceholderText("Choose output path…")
        row.addWidget(self._folder, 1)

        fb = QPushButton()
        fb.setIcon(QIcon(ICO_FOLDER))
        fb.setIconSize(QSize(12, 12))
        fb.setFixedSize(28, 28)
        fb.setToolTip("Browse")
        fb.setCursor(Qt.PointingHandCursor)
        fb.clicked.connect(self._browse)
        if HAS_SHADOW:
            fb_idle = QGraphicsDropShadowEffect()
            fb_idle.setBlurRadius(0); fb_idle.setOffset(0, 0)
            fb_idle.setColor(QColor(255, 255, 255, 0))
            fb.setGraphicsEffect(fb_idle)
        fb.installEventFilter(self)
        row.addWidget(fb)
        body_l.addLayout(row)
        body_l.addSpacing(14)

        # gd version
        body_l.addWidget(field_label("GD VERSION"))
        self._combo = BWCombo()
        self._combo.setFixedHeight(30)
        self._combo.addItem("Fetching versions…")
        self._combo.setEnabled(False)
        body_l.addWidget(self._combo)
        body_l.addSpacing(18)

        # thin rule
        rule = QWidget(); rule.setFixedHeight(1)
        rule.setStyleSheet(f"background: {BORDER}; border: none;")
        body_l.addWidget(rule)
        body_l.addSpacing(16)

        # run button — centered, not full width
        run_row = QHBoxLayout()
        run_row.addStretch()
        self._run = RunButton()
        self._run.setText("RUN PATCHER")
        self._run.setFixedHeight(34)
        self._run.setFixedWidth(160)
        self._run.setCursor(Qt.PointingHandCursor)
        self._run.setEnabled(False)
        self._run.clicked.connect(self._start)
        if HAS_SHADOW:
            self._run_shadow = QGraphicsDropShadowEffect()
            self._run_shadow.setBlurRadius(0)
            self._run_shadow.setOffset(0, 0)
            self._run_shadow.setColor(QColor(255, 255, 255, 0))
            self._run.setGraphicsEffect(self._run_shadow)
        run_row.addWidget(self._run)
        run_row.addStretch()
        body_l.addLayout(run_row)
        body_l.addSpacing(8)

        # progress bar
        self._prog = QProgressBar()
        self._prog.setRange(0, 100); self._prog.setValue(0)
        self._prog.setTextVisible(False)
        self._prog.setFixedHeight(2)
        self._prog.setVisible(False)
        body_l.addWidget(self._prog)

        # ── log panel (hidden until run) ──────────────────────────────────────
        self._log_panel = QTextEdit()
        self._log_panel.setReadOnly(True)
        self._log_panel.setVisible(False)
        self._log_panel.setFixedHeight(90)
        self._log_panel.setLineWrapMode(QTextEdit.NoWrap)
        self._log_panel.setStyleSheet(f"""
            QTextEdit {{
                background: {SURFACE};
                color: {TXT_MID};
                border: none;
                border-top: 1px solid {BORDER};
                font-family: Consolas;
                font-size: 10px;
                padding: 6px 10px;
            }}
            QScrollBar:vertical {{
                background: {BG}; width: 3px; border: none;
            }}
            QScrollBar::handle:vertical {{
                background: {BORDER_A}; border-radius: 1px;
            }}
            QScrollBar::add-line:vertical,
            QScrollBar::sub-line:vertical {{ height: 0; }}
            QScrollBar:horizontal {{ height: 0; border: none; }}
        """)
        body_l.addWidget(self._log_panel)

        body_l.addStretch()
        vr.addWidget(body, 1)

        # ──────────────────────────────────────────────────── STATUS BAR ──────
        sbar = QWidget()
        sbar.setFixedHeight(26)
        sbar.setStyleSheet(
            f"background: {SURFACE}; border-top: 1px solid {BORDER};")
        sbar_l = QHBoxLayout(sbar)
        sbar_l.setContentsMargins(16, 0, 16, 0)
        sbar_l.setSpacing(6)

        self._dot = QLabel("●")
        self._dot.setFont(QFont("Consolas", 6))
        self._dot.setFixedWidth(8)
        self._dot.setStyleSheet(
            f"color: {TXT_LO}; background: transparent; border: none;")

        self._status = QLabel("IDLE")
        self._status.setFont(QFont("Consolas", 8))
        self._status.setStyleSheet(
            f"color: {TXT_LO}; background: transparent; border: none;"
            f" letter-spacing: 2px;")

        sbar_l.addWidget(self._dot)
        sbar_l.addWidget(self._status)
        sbar_l.addStretch()

        ver_tag = QLabel("v9")
        ver_tag.setFont(QFont("Consolas", 8))
        ver_tag.setStyleSheet(
            f"color: {TXT_LO}; background: transparent; border: none;")
        sbar_l.addWidget(ver_tag)
        vr.addWidget(sbar)

        # ── worker ────────────────────────────────────────────────────────────
        self._thread = QThread()
        self._worker = Worker()
        self._worker.moveToThread(self._thread)
        self._worker.version_loaded.connect(self._on_loaded)
        self._worker.progress.connect(self._on_progress)
        self._worker.log.connect(self._on_log)
        self._worker.finished.connect(self._on_done)
        self._worker.update_available.connect(self._on_update_available)
        self._thread.start()
        self._worker.api_url = self.api_url
        # kick off GD detection + version fetch in parallel via singleShot
        QTimer.singleShot(0,  self._worker.detect_gd)
        QTimer.singleShot(80, self._worker.fetch_versions)

    # ── glow event filter for small buttons ───────────────────────────────────
    def eventFilter(self, obj, event):
        from PySide6.QtCore import QEvent
        if HAS_SHADOW and isinstance(obj, QPushButton):
            if event.type() == QEvent.Enter:
                fx = obj.graphicsEffect()
                if fx and isinstance(fx, QGraphicsDropShadowEffect):
                    fx.setBlurRadius(16)
                    fx.setColor(QColor(255, 255, 255, 90))
            elif event.type() == QEvent.Leave:
                fx = obj.graphicsEffect()
                if fx and isinstance(fx, QGraphicsDropShadowEffect):
                    fx.setBlurRadius(0)
                    fx.setColor(QColor(255, 255, 255, 0))
        return super().eventFilter(obj, event)

    # ── logging ───────────────────────────────────────────────────────────────
    _LOG_C    = {"OK": LOG_OK, "ERR": LOG_ERR, "WARN": LOG_WARN,
                 "SKIP": LOG_SKIP, "INFO": LOG_INFO}
    _log_lines: list = []

    def _log(self, msg, level="INFO"):
        col = self._LOG_C.get(level, LOG_INFO)
        self._log_lines.append(f'<span style="color:{col}">{msg}</span>')

    def _append_log_panel(self, msg, level="INFO"):
        col = self._LOG_C.get(level, LOG_INFO)
        self._log_panel.append(f'<span style="color:{col}">{msg}</span>')
        sb = self._log_panel.verticalScrollBar()
        sb.setValue(sb.maximum())

    def _set_status(self, text, active=False):
        col = TXT_HI if active else TXT_LO
        self._status.setText(text)
        self._status.setStyleSheet(
            f"color: {col}; background: transparent; border: none;"
            f" letter-spacing: 2px;")
        self._dot.setStyleSheet(
            f"color: {col}; background: transparent; border: none;")

    # ── slots ─────────────────────────────────────────────────────────────────
    def open_settings(self):
        dlg = SettingsDialog(self, self.api_url)
        dlg.download_only.setChecked(self.download_only)
        dlg.theme_changed.connect(self._rebuild_stylesheet)
        prev_theme = _CURRENT_THEME
        if dlg.exec() == QDialog.Accepted:
            s = dlg.get_settings()
            self.download_only = s["download_only"]
            self._worker.download_only = self.download_only
            if s["api_url"] != self.api_url:
                self.api_url = s["api_url"]
                self._worker.api_url = self.api_url
                self._set_status("FETCHING", active=True)
                self._combo.clear()
                self._worker.fetch_versions()
            # apply final chosen theme
            self._rebuild_stylesheet(s["theme"])
        else:
            # cancelled — revert to previous theme
            apply_theme(prev_theme)
            self._rebuild_stylesheet(prev_theme)

    def _rebuild_stylesheet(self, theme_name: str):
        """Re-apply the main window stylesheet after a theme change."""
        apply_theme(theme_name)
        self.setStyleSheet(f"""
            QMainWindow, QWidget#root {{
                background: {BG};
            }}
            QLineEdit {{
                background: {BG}; color: {TXT_HI};
                border: 1px solid {BORDER}; border-radius: 3px;
                padding: 0 8px; font-family: Consolas; font-size: 11px;
                min-height: 28px; selection-background-color: {TXT_MID};
            }}
            QLineEdit:focus  {{ border-color: {BORDER_F}; }}
            QLineEdit:hover  {{ border-color: {BORDER_A}; }}
            QPushButton {{
                background: {BG}; color: {TXT_MID};
                border: 1px solid {BORDER}; border-radius: 3px;
                padding: 0 10px; font-family: Consolas; font-size: 11px;
                font-weight: bold; min-height: 28px;
            }}
            QPushButton:hover    {{ border-color: {BORDER_A}; color: {TXT_HI}; }}
            QPushButton:disabled {{ color: {TXT_LO}; border-color: {BORDER}; }}
            QPushButton:focus    {{ outline: none; }}
            QScrollBar:vertical {{
                background: {BG}; width: 4px; border: none;
            }}
            QScrollBar::handle:vertical {{
                background: {BORDER_A}; border-radius: 2px; min-height: 20px;
            }}
            QScrollBar::handle:vertical:hover {{ background: {TXT_MID}; }}
            QScrollBar::add-line:vertical,
            QScrollBar::sub-line:vertical {{ height: 0; }}
            QProgressBar {{
                background: {BORDER}; border: none;
                border-radius: 1px; max-height: 2px;
            }}
            QProgressBar::chunk {{
                background: {TXT_HI}; border-radius: 1px;
            }}
            QToolTip {{
                background: {SURFACE}; color: {TXT_HI};
                border: 1px solid {BORDER_A}; padding: 4px 8px;
                font-family: Consolas; font-size: 11px;
            }}
            QComboBox               {{ background: transparent; border: none; }}
            QComboBox::drop-down    {{ border: none; width: 0; }}
            QComboBox::down-arrow   {{ image: none; width: 0; height: 0; }}
            QComboBox QAbstractScrollArea {{
                background: {BG}; border: 1px solid {BORDER_A}; border-radius: 4px;
            }}
        """)
        # update sub-widgets that cache colors
        self._dot.setStyleSheet(f"color: {TXT_LO}; background: transparent; border: none;")
        self._status.setStyleSheet(
            f"color: {TXT_LO}; background: transparent; border: none; letter-spacing: 2px;")


    def _browse(self):
        f = QFileDialog.getExistingDirectory(
            self, "Select Output Folder", self._folder.text())
        if f:
            self._folder.setText(f)

    @Slot(list, dict)
    def _on_loaded(self, versions, _vd):
        self._combo.clear()
        self._combo.setEnabled(bool(versions))
        if versions:
            self._combo.addItems(versions)
            self._run.setEnabled(True)
            self._ver_lbl.setText(f"{len(versions)} versions")
            self._ver_lbl.setVisible(True)
            self._set_status("READY")
        else:
            self._combo.addItem("No versions available")
            self._run.setEnabled(False)
            self._ver_lbl.setVisible(False)
            self._set_status("NO VERSIONS")

    @Slot(str, str)
    def _on_update_available(self, tag: str, dl_url: str):
        self._update_url = dl_url
        self._update_btn.setToolTip(f"{tag} available — click to update")
        self._update_btn.setVisible(True)

    def _do_update(self):
        """Download the new exe from GitHub releases, launch it, then quit."""
        import subprocess
        url = getattr(self, "_update_url", "")
        if not url:
            return
        tmp = Path(tempfile.gettempdir()) / "MHC_update.exe"
        self._update_btn.setText("↓ ...")
        self._update_btn.setEnabled(False)

        def _dl():
            try:
                req = urllib.request.Request(url, headers={"User-Agent": "MHC"})
                with urllib.request.urlopen(req, timeout=120) as r, open(tmp, "wb") as f:
                    while chunk := r.read(65536):
                        f.write(chunk)
                subprocess.Popen([str(tmp)])
                QApplication.quit()
            except Exception:
                self._update_btn.setText("↑ UPDATE")
                self._update_btn.setEnabled(True)

        QTimer.singleShot(0, _dl)

    @Slot(int, str)
    def _on_progress(self, val, txt):
        self._prog.setValue(val)
        self._set_status(txt.upper(), active=True)

    @Slot(str, str)
    def _on_log(self, msg, level):
        # intercept GD detection signal
        if msg.startswith("__GD_FOUND__"):
            path = msg[len("__GD_FOUND__"):]
            if path and os.path.isdir(path):
                self._folder.setText(path)
            return
        self._log(msg, level)
        # only show in panel if it's running or visible
        if self._log_panel.isVisible():
            self._append_log_panel(msg, level)

    def _start(self):
        out = self._folder.text()
        if not os.path.isdir(out):
            QMessageBox.warning(self, "Invalid Folder",
                                "The selected output folder does not exist.")
            return
        self._run.setEnabled(False)
        self._prog.setValue(0)
        self._prog.setVisible(True)
        self._log_lines.clear()
        self._log_panel.clear()
        self._log_panel.setVisible(True)
        # expand window to fit log panel
        self.setFixedSize(400, 310 + 90)
        self._set_status("RUNNING", active=True)
        self._worker.crack(self._combo.currentText(), out)

    @Slot(bool, str)
    def _on_done(self, success, msg):
        self._run.setEnabled(True)
        self._prog.setVisible(False)
        self._set_status("DONE" if success else "ERROR", active=success)
        if success:
            QMessageBox.information(self, "Complete", msg)
        else:
            QMessageBox.critical(self, "Error", msg)
        # collapse log panel after dismissing dialog
        self._log_panel.setVisible(False)
        self.setFixedSize(400, 310)

    def closeEvent(self, event):
        self._thread.quit()
        self._thread.wait()
        event.accept()


# ═══════════════════════════════════════════════════════════════════════════════
#  ENTRY
# ═══════════════════════════════════════════════════════════════════════════════
if __name__ == "__main__":
    app = QApplication(sys.argv)
    app.setStyle("Fusion")

    pal = QPalette()
    pal.setColor(QPalette.Window,          QColor(BG))
    pal.setColor(QPalette.WindowText,      QColor(TXT_HI))
    pal.setColor(QPalette.Base,            QColor(BG))
    pal.setColor(QPalette.AlternateBase,   QColor(SURFACE))
    pal.setColor(QPalette.ToolTipBase,     QColor(SURFACE))
    pal.setColor(QPalette.ToolTipText,     QColor(TXT_HI))
    pal.setColor(QPalette.Text,            QColor(TXT_HI))
    pal.setColor(QPalette.Button,          QColor(SURFACE))
    pal.setColor(QPalette.ButtonText,      QColor(TXT_HI))
    pal.setColor(QPalette.BrightText,      QColor("#ffffff"))
    pal.setColor(QPalette.Link,            QColor(TXT_HI))
    pal.setColor(QPalette.Highlight,       QColor(TXT_MID))
    pal.setColor(QPalette.HighlightedText, QColor("#000000"))
    app.setPalette(pal)

    w = MainWindow()
    w.show()
    sys.exit(app.exec())
