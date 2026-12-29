"""Optional SDK smoke test. mcptests starts a loopback-only server with two simulated channels."""
import asyncio
import json
import os
import sys
from urllib.parse import urlsplit

import httpx
from mcp import ClientSession
from mcp.client.streamable_http import streamable_http_client


async def verify(url):
    endpoint = urlsplit(url)
    assert endpoint.hostname == "127.0.0.1" and endpoint.scheme == "http"
    token = os.environ.pop("MS_MCP_TEST_TOKEN", "")
    auth = {"Authorization": "Bearer " + token} if token else {}
    async with httpx.AsyncClient(headers=auth, trust_env=False) as client:
        async with streamable_http_client(url, http_client=client) as (reader, writer, _):
            async with ClientSession(reader, writer) as session:
                await session.initialize()
                tools = (await session.list_tools()).tools
                assert {t.name for t in tools} == {"list_channels", "search_logs", "get_context"}

                async def call(name, args):
                    result = await session.call_tool(name, args)
                    assert not result.isError
                    return json.loads(result.content[0].text)

                channels = (await call("list_channels", {}))["channels"]
                assert [c["port"] for c in channels] == ["DEMO1", "DEMO2"]
                markers = (await call("search_logs", {"keywords": ["测试"], "kind": "markers"}))["events"]
                assert len(markers) == 2 and markers[0]["time_ms"] == markers[1]["time_ms"]
                context = await call("get_context", {"event_id": markers[0]["id"]})
                assert {e["channel_id"] for e in context["events"]} == {1, 2}


if __name__ == "__main__":
    asyncio.run(verify(*sys.argv[1:]))
