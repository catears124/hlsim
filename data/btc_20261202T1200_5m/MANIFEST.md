# BTC-PERP pilot, 2026-12-02 12:00-12:05 UTC

From 0xArchive (free plan), Hyperliquid, symbol BTC. Window `start=1796212800000 end=1796213100000` (unix ms), downloaded 2026-12-03. Files in `raw/` are exactly what the server sent. Cost 53 credits.

## Files

| file | what | rows |
|---|---|---|
| `l4_diffs.ndjson` | websocket replay of `l4_diffs`: snapshot + 30 batches | 146,786 diffs |
| `l4_orders.ndjson` | websocket replay of `l4_orders` (order lifecycle) | 147,313 events |
| `l4_final_snapshot.json` | REST L4 book at 12:05:00, full depth | 58,492 orders |
| `trades.p0000.json`, `trades.p0001.json` | REST trades, one row per side | 1,842 rows, 921 trades |
| `prices.p0000.json` | mark/oracle/mid, ~1 per minute | 5 |
| `open_interest.p0000.json` | OI, mark, oracle, volume | 5 |
| `funding.p0000.json` | funding rate and premium | 5 |
| `meta_*.json` | instrument info from 0xArchive and Hyperliquid (current, not from the window) | |

## How it was downloaded

```bash
. data/oxa_env.sh
$OXA stream replay l4_diffs  BTC --start 2026-12-02T12:00:00Z --end 2026-12-02T12:05:00Z > raw/l4_diffs.ndjson
$OXA stream replay l4_orders BTC --start 2026-12-02T12:00:00Z --end 2026-12-02T12:05:00Z > raw/l4_orders.ndjson
```

REST calls (header `0xArchive-Version: 2026-10-01`, following the cursor until `has_more` is false):

```
GET /v1/hyperliquid/orderbook/BTC/l4?timestamp=1796213100000
GET /v1/hyperliquid/trades/BTC?start=...&end=...&limit=1000
GET /v1/hyperliquid/prices/BTC?start=...&end=...&limit=1000
GET /v1/hyperliquid/openinterest/BTC?start=...&end=...&limit=1000
GET /v1/hyperliquid/funding/BTC?start=...&end=...&limit=1000
GET /v1/hyperliquid/instruments, /instruments/BTC, /spot/pairs
POST https://api.hyperliquid.xyz/info {"type":"meta"} and {"type":"spotMeta"}
```

## Formats

- snapshot `data`: `bids[]`/`asks[]` of `{oid, price, side, size, timestamp, user_address}` in queue order, plus `bid_count`, `ask_count`. The message also has `last_block_number`.
- diff: `{bn, ts, oid, user, side, px, dt, sz, insertBefore}`. `dt` is new/update/remove, `sz` is missing on remove, `insertBefore` is the oid the new order goes in front of (missing = back of the queue).
- l4_orders: `{bn, ts, oid, user, side, px, sz, status, type, tif, ...}`.
- final snapshot: same as the snapshot but prices are floats.
- trades: `{trade_id, order_id, side, price, size, timestamp, crossed, user_address, fee, ...}`, `crossed` = taker. Numbers are strings.

## Checked

- snapshot lengths match the counts (34,712 / 23,652 at the start, 34,826 / 23,666 at the end)
- block numbers never go down, first block = snapshot block + 1, no gap messages
- no updates/removes for unknown orders, no duplicate new orders, all 7,849 insertBefore targets exist
- snapshot + all diffs = the REST final snapshot exactly, order by order in queue order (both at block 1242739864)

## Caveats

- The snapshot is from 11:58:41, so 23,331 diffs are before 12:00. They're only there to roll the book forward.
- The final snapshot was built by the server from its own checkpoint at 12:04:41, so it shares the last 19 seconds of diffs with ours.
- Diffs in the same block have no sequence number, array order is the order.
- Trades don't pair maker and taker order ids directly, match the two rows of each `trade_id`.
- Credit cost per stream isn't known, only the 53 total.
