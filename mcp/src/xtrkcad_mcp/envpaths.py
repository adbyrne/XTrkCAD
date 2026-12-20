"""Folders the server is told about in its environment.

Settings typed into a desktop app's JSON config easily pick up a stray
space or quotes (" C:\\Users\\you\\Layouts" from a copy and paste): a path
that never exists, with nothing to say why. The value is cleaned up here,
once, for every variable that names a folder.
"""

from __future__ import annotations

import os
from pathlib import Path


def env_path(name: str) -> Path | None:
    """The folder in environment variable ``name``, or None when unset or
    blank: surrounding spaces and quotes dropped, ``~`` expanded."""
    value = os.environ.get(name, "").strip().strip("\"'").strip()
    return Path(value).expanduser() if value else None
