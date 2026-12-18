"""Exercise the Windows update proxy path without changing the user's Internet Settings."""

from __future__ import annotations

import os
from pathlib import Path
import socket
import subprocess

import pytest

from native_qt import build_native_qt


@pytest.fixture(scope="module")
def executable(tmp_path_factory):
    return build_native_qt(
        tmp_path_factory, "bread-update-proxy", "replaylab/tests/fixtures/update_proxy_native.cpp"
    )


@pytest.fixture
def resolve(executable):
    program, env = executable
    env = {k: v for k, v in env.items() if not k.upper().endswith("_PROXY")}

    def query(port, *, host="update.invalid", **overrides):
        result = subprocess.run(
            [str(program), str(port), f"https://{host}/releases/latest"],
            env={**env, **overrides},
            capture_output=True,
            text=True,
            timeout=15,
        )
        assert result.returncode == 0, result.stderr
        if port == "cancel":
            return
        https, all_proxy, no_proxy, proxied = result.stdout.splitlines()
        assert int(proxied) == bool(https or all_proxy)
        return {"HTTPS_PROXY": https, "ALL_PROXY": all_proxy, "NO_PROXY": no_proxy}

    return query


def test_closing_request_discards_pending_proxy_result(resolve):
    resolve("cancel", host="cancel.invalid")


def test_system_proxy_connects_through_windows_curl(resolve):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(2)
        server = "127.0.0.1:%d" % listener.getsockname()[1]
        route = resolve(listener.getsockname()[1])
        assert route["HTTPS_PROXY"] == "http://" + server
        curl = Path(os.environ["SystemRoot"]) / "System32/curl.exe"
        env = {k: v for k, v in os.environ.items() if not k.upper().endswith("_PROXY")}
        with subprocess.Popen(
            [
                str(curl),
                "-q",
                "--silent",
                "--max-time",
                "3",
                "--proto",
                "=https",
                "https://update.invalid/",
            ],
            env={**env, **route},
        ) as client:
            conn, _ = listener.accept()
            with conn:
                conn.settimeout(2)
                assert conn.recv(4096).startswith(b"CONNECT update.invalid:443 ")
                conn.sendall(b"HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\n\r\n")
            assert client.wait(timeout=4) != 0


def test_system_bypass_and_no_proxy(resolve):
    assert not resolve(7890, host="direct.invalid")["HTTPS_PROXY"]
    assert not resolve(7890, NO_PROXY="*")["HTTPS_PROXY"]
    route = resolve(7890, NO_PROXY="update.invalid")
    assert route["HTTPS_PROXY"] == "http://127.0.0.1:7890"
    assert route["NO_PROXY"] == "update.invalid"


@pytest.mark.parametrize("name", ["HTTPS_PROXY", "https_proxy", "ALL_PROXY", "all_proxy"])
def test_explicit_environment_wins(resolve, name):
    value = "http://127.0.0.1:1234"
    route = resolve(7890, **{name: value}, no_proxy="github.com")
    assert route[name.upper()] == value
    assert route["NO_PROXY"] == "github.com"
    if name.upper() == "ALL_PROXY":
        assert not route["HTTPS_PROXY"]
