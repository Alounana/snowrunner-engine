"""Pytest configuration and shared path/option hooks for SnowRunner tools tests."""
from __future__ import annotations

from pathlib import Path
import sys

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))


def pytest_addoption(parser):
    parser.addoption("--release-zip", action="store", default=None, help="Offline release zip for isolated install regression")
    parser.addoption("--frontend-tests", action="store", default=None, help="Path to SRConfig.Tests.dll for WPF preview")
