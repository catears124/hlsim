# CS 201 Project 5: Hyperliquid BTC order book simulator

This project replays real order-level (L4) data from Hyperliquid's BTC perpetual market and rebuilds the order book exactly, order by order. On top of that it's a reinforcement learning environment: agents connect over TCP, place orders against the real book, and get a reward every step. I trained a SAC market maker on it.

The environment (order book, matching, server) is C++. The command line, Gymnasium wrapper, training, live view and benchmarks are Python, which talks to the C++ programs.

## Running it

```
make                       # builds replay.exe and server.exe in build/
python -m hlsim train      # trains the SAC market maker until it stops improving (stop/resume any time)
python -m hlsim eval       # tests it on hours it didn't train on (17 to 19 Nov)
make demo                  # live order book with the SAC agent and a random agent
python -m hlsim replay     # rebuilds the 5 minute sample and checks it against the real final book
python -m hlsim bench      # benchmarks
make clean                 # removes just those executables; keeps trained models
```

Building needs MSYS2 UCRT64 g++, make and zstd. After building, download the [trained SAC model](https://github.com/catears124/hlsim/releases/download/v1.0/sac_mm.zip) into `build/sac_mm.zip` to run demo or evaluation without training. Replay uses Python 3; training, evaluation and the demo's SAC agent need `gymnasium` and `stable-baselines3`.

## Files

| file | what it does |
|---|---|
| `src/include/avl.hpp` | AVL tree |
| `src/include/book.hpp` | order book: AVL tree of price levels, linked list of orders per level, hash map of order ids |
| `src/include/exchange.hpp` | matching engine, accounts, and the rules for mixing real orders with bot orders |
| `src/include/data.hpp`, `src/include/json.hpp` | reading the data files |
| `src/replay.cpp` | rebuilds the book from the data and checks it |
| `src/server.cpp` | the exchange server / RL environment the agents connect to |
| `hlsim/` | Python: command line, Gymnasium wrapper, SAC training, live view, socket client, benchmarks |

## The data

The data is from 0xArchive. An L4 file starts with a snapshot of every resting order (in queue order), then a list of diffs:
- `new`: an order was added. Some have `insertBefore`, meaning the order goes in front of a specific order instead of at the back of the queue.
- `update`: an order's size changed (it got partly filled).
- `remove`: the order is gone (filled or cancelled).

There's also a trade file with every fill. The sample used by default is 5 minutes (2 Dec 2026, 12:00 to 12:05 UTC) plus a separate snapshot of the real book at 12:05 to check against. A downloader has also collected several days of hourly files.

## Data structures

The order book needs to do three things fast: find the best price, keep orders at a price in time order, and find any order by id (to update or remove it).

| structure | used for | cost |
|---|---|---|
| AVL tree, one per side | price -> price level | insert, delete, find O(log L) |
| doubly linked list, one per price level | orders at that price in queue order | add to back, remove, insert in front of an order: O(1) |
| `std::unordered_map` | order id -> order | O(1) average |

To remove or update an order, the hash map finds it, and the linked list lets us unlink it without searching. The AVL tree only changes when a price level gets created or becomes empty.

`insertBefore` turned out to matter a lot. In six hours of data, 770,679 out of 5.1 million new orders (about 14%) jump in front of an existing order. With a plain queue the rebuilt book would be wrong. With the linked list plus the hash map it's still O(1): find the target, link the new order in front of it.

The AVL tree rotates nodes after insertion and deletion to keep its height logarithmic.

Prices are stored as integers in tenths of a dollar and sizes in units of 0.00001 BTC, so there's no floating point error when comparing with the real book.

## Results

### Rebuilding the real book

```
$ python -m hlsim replay
applied 146,786 diffs (7,849 priority inserts) in 0.23s
end: 58,492 orders, 9,835 bid / 13,271 ask levels, AVL heights 15 / 15
problems: 0
matches final snapshot: exact match
OK
```

Every price level, order id, size and queue position matches the real book at 12:05. Every diff is also checked as it's applied: an update or remove for an order we don't have, a new order with an id we already have, or an `insertBefore` target that isn't there counts as a problem. With the archive files it works across hours: each hour's file starts with a snapshot taken a little before the previous hour ended, so the reader skips the blocks it already applied.

Six archive hours in a row (4 Nov 2026, 06:00 to 12:00 UTC): 10,311,606 diffs, 770,679 of them priority inserts, 0 problems. If an hour is left out (5 Nov 01:00 then 03:00), the replay reports 2,880 problems; with one batch line deleted from the 5 minute sample it reports 570 and the final book doesn't match.

### Benchmarks

From `python -m hlsim bench` (`hlsim/bench.py`), which runs the C++ `replay.exe` on the sample 5 times and reports the median time measured inside the C++ program:

| diffs | priority inserts | seconds | diffs/s (read + parse + apply) |
|---:|---:|---:|---:|
| 146,786 | 7,849 | 0.212 | 692,387 |

The timer has millisecond resolution, so this is rough.

## The exchange (the RL environment)

The server is a reinforcement learning environment. Each step (100 ms of market time by default) it sends every agent an observation and a reward, and waits for its actions. One episode is one replay of a data file.

Each agent trades against a separate copy of the order book, so one agent's orders cannot fill another's. Every copy also checks the history like the replay does, and the summary at the end says `"ok":0` if any diff didn't fit.

Reward for each step = change in the agent's equity (realized PnL - fees + unrealized PnL at the mid) - λ · position² · seconds. The second part punishes holding inventory. λ is `--lambda` and defaults to 1.

Order types: GTC (rests if not filled), IOC (fill what you can, cancel the rest), ALO (post-only, rejected if it would cross). Agents can also cancel and modify; a rejected order or modify changes nothing. Fees are Hyperliquid's base tier: 0.045% for takers and 0.015% for makers, no rebates.

The tricky part is that history keeps happening after an agent trades. If an agent buys from a real order, the real data doesn't know that, so a later real update could put the size back. The exchange keeps track of this:
- size an agent took from a real order is subtracted from that order's later updates, and an order an agent took completely never comes back
- a new real order that crosses an agent's order trades with it
- a real trade fills agent orders that were ahead of the real maker in the queue
- if an `insertBefore` target was taken by an agent, the new order goes to the back of the queue

Agents only see what a real trader would see: 20 levels of total size per price, public trades, their own orders and their own account. No wallet addresses or other people's order ids.

`hlsim/env.py` wraps this as a Gymnasium environment so normal RL libraries can use it. It doesn't do any simulation itself, it starts the server, turns the observation JSON into 13 numbers, and turns the agent's 2 numbers into orders.

### Same result every run

Running the same simulation twice gives the same results, and adding a second agent doesn't change anything for the first one. The server reads replies in the order of the agents' sorted names, so it doesn't matter who connects or replies first.

### Protocol example

```
agent  -> {"type":"hello","name":"sac-1"}
server -> {"channel":"step","step":42,"levels":[[{"px":"59999.0","sz":"23.22319","n":53},...],[...]],"mid":59999.50,"reward":0.0123,
           "account":{"position":"0.01000",...},"trades":[...],"openOrders":[...],"responses":[...]}
agent  -> {"step":42,"actions":[{"type":"order","orders":[{"a":0,"b":true,"p":"59996.0","s":"0.01000","r":false,"t":{"limit":{"tif":"Alo"}}}]}]}
```

The last message has `"channel":"end"`, which is the end of the episode.

## Example: a SAC market maker

To show the environment works with a normal RL library, I had AI write a Gymnasium wrapper (`hlsim/env.py`) and trained stable-baselines3's SAC on it. Fees are the base tier (0.015% maker), no rebates.

- observation (13 numbers): book imbalance over the top 1, 5 and 20 levels, spread, position, unrealized PnL, mid change over the last 10 s, 60 s and 5 min, volatility over the last minute, trade flow over the last 10 s and 60 s, and how far into the hour it is
- action (2 numbers): how far ($0 to $60) behind the best bid and best ask to quote 0.01 BTC. Max position 0.05 BTC. Quotes $50+ away almost never fill, so the agent can choose to stay out
- reward: from the server (equity change - λ · position² · seconds, λ = 0.2)
- 1 second steps, γ = 0.999 (about a 17 minute horizon), 4 hours played at once

Training uses 258 hours (4 to 14 Nov). Every 100,000 steps the agent is checked on 12 hours from 15 to 16 Nov, and the version with the best profit after fees is kept. Training stopped by itself at 1,000,000 steps (3.5 hours on an RTX 4060 laptop) after 5 checks without improving:

| step | profit per hour after fees | profitable hours (of 12) |
|---:|---:|---:|
| 100,000 | -$1.93 | 6 |
| 200,000 | -$9.23 | 4 |
| 400,000 | -$4.28 | 4 |
| 600,000 | -$2.98 | 4 |
| 800,000 | -$11.71 | 1 |
| 1,000,000 | -$8.35 | 2 |

The best was the first check, so more training only overfit to noise in the training hours. Then `python -m hlsim eval` tested the kept model on all 54 hours from 17 to 19 Nov, which it never saw, against always quoting at the best price:

| | SAC | always at best price |
|---|---:|---:|
| total | -$364.20 | -$9,593.45 |
| per hour | -$6.74 | -$177.66 |
| profitable hours | 23 of 54 | 0 of 54 |

SAC loses 26 times less. It learned to quote far away and mostly stay out, and in quiet hours it often makes a few dollars. Most of its losses are in the busy hours around the US market open (15:00 to 17:00 UTC), e.g. -$68.89 on 17 Nov 15:00.

Why it can't make money: the BTC spread is almost always $1 at around $78,000, but a maker buy and sell costs 0.03% in fees, about $23 per BTC. So the spread pays back less than 5% of the fees, and any profit has to come from guessing where the price goes next. On 6 test hours I also split out the fees:

| | volume per hour | fees per hour | profit before fees |
|---|---:|---:|---:|
| SAC | $18,101 | $2.72 | +$3.22 |
| always at best price | $549,973 | $82.50 | -$64.53 |

The simple strategy loses money even before fees: it gets filled right before the price moves against it (adverse selection). That means trading more to reach Hyperliquid's lower fee tiers wouldn't help: at 0% fees it still loses about 0.012% of what it trades, which is more than the best rebate (0.003%) pays.

## Limitations and future work

- Real traders don't react to the agents, the history just plays back with the rules above.
- Agents don't trade with each other: each one gets its own copy of the market. Putting several agents in the same book (multi-agent) is future work.
- No latency, margin, liquidations or funding.
- No self-trade prevention.
- Only BTC.
