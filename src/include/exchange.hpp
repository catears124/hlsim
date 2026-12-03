#include <unordered_map>

#include "data.hpp"

const int GTC=0;
const int IOC= 1;
const int ALO= 2;

// hyperliquid's base fee tier
const double TAKER_FEE= 0.00045;
const double MAKER_FEE = 0.00015;

struct Account
{
    int64_t pos = 0;  //  SZ_SCALE
    double entry= 0;
    double realized=0;
    double fees=0;
    double equity= 0;  // last observation
    long maker_fills= 0;
    long taker_fills = 0;
    long orders = 0;
    long cancels=0;
    long rejects= 0;
};


// one resting order and how much of it a trade takes
struct Fill
{
    Order* order;
    int64_t size;
};



class Exchange
{
 public:
    Book book;
    Account account;
    std::string tape;  // public trades since the prev obs.
    long diffs = 0;
    long priority= 0;  // new orders with insertBefore
    long problems = 0;  //IGNORE AHAHAHAH

    void on_diff(const Diff& d)
    {
        diffs++;
        if (d.type == 'n')
        {
            Order* before = nullptr;
            if (d.before)
            {
                priority++;
                before = book.find(d.before);
                if ((!before && !taken.count(d.before))||(before&&before->px != d.px))
                    { problems++; }
            }

            if (book.find(d.oid))
            {
                problems++;
                return;
            }

            // a real order first trades with agent orders it crosses
            int64_t left= d.sz-match(false, d.side, d.px, d.sz, 0);
            if (left < d.sz)
            {
                taken[d.oid] = d.sz - left;
            }

            if (left > 0)
            {
                book.add(d.oid, d.side, d.px, left, false, before);
            }

            return;
        }

        Order* order = book.find(d.oid);
        int64_t wanted_size = d.sz;
        if (taken.count(d.oid))
        {
            wanted_size-=taken[d.oid];
        } else
        if (!order) { problems++;}///dabsdbsaddjhasddajshkdajksd
        if (order&& d.type == 'u' && (wanted_size > 0||!taken.count(d.oid)))
        {
            book.resize(order, wanted_size);
        } else
        if (order)
        {
            book.remove(order);
        }

        if (d.type == 'r')
            { taken.erase(d.oid); }
    }

    // simulated FIFO
    void on_trade(const Trade& t)
    {
        char buf[100];
        snprintf(buf, sizeof buf, ",{\"px\":\"%.1f\",\"sz\":\"%.5f\",\"side\":\"%c\"}",
                 t.px/(double)PX_SCALE, t.sz / (double)SZ_SCALE, "BA"[1 - t.maker_side]);
        tape += buf;
        match(false, 1-t.maker_side, t.px, t.sz, t.oid);
    }

    // hl-style {"type":"order"|"cancel"|"modify",..}
    std::string act(const Json& a)
    {
        std::string type= a["type"].s;
        std::vector<std::string> statuses;
        if (type == "order")
        {
            for (const Json& w : a["orders"].items)
            {
                statuses.push_back(order(w, 0));
            }

        } else
        if (type == "modify")
        {
            statuses.push_back(order(a["order"], strtoull(a["oid"].s.c_str(), nullptr, 10)));
        } else
        if (type == "cancel")
        {
            for (const Json& c : a["cancels"].items)
            {
                Order* o = book.find(strtoull(c["o"].s.c_str(), nullptr, 10));
                if (!o || !o->agent)
                {
                    statuses.push_back("{\"error\":\"Order was never placed, already canceled, or filled.\"}");
                    continue;
                }

                book.remove(o);
                account.cancels++;
                statuses.push_back("\"success\"");
            }

        } else
        {
            type = "unknown"; 
            statuses.push_back("{\"error\":\"Unknown action type.\"}");
        }

        std::string joined;
        for (size_t i = 0; i<statuses.size(); i++)
        {
            if (statuses[i].compare(0, 8, "{\"error\"") == 0)
            {
                account.rejects++;
            }

            if (i>0)
            {
                joined += ",";
            }

            joined += statuses[i];
        }

        return "{\"status\":\"ok\",\"response\":{\"type\":\"" + type + "\",\"data\":{\"statuses\":[" + joined + "]}}}";
    }

    // t20 levels aand a public trades plus its own acc/orders and  reward for its last action
    std::string observation(const std::string& channel, int step, uint64_t time, const std::string& responses, double penalty, uint64_t step_ms)
    {
        // forget orders that were filled or canceled, and count the rest per side
        int open[2] = {0, 0};
        size_t kept = 0;
        for (size_t i=0; i< resting.size(); i++)
        {
            Order* x= book.find(resting[i]);
            if (x)
            {
                resting[kept]=resting[i];
                kept++;
                open[x->side]++;
            }

        }

        resting.resize(kept);

        std::string levels;
        std::string mine;
        char buf[400];
        for (int s=0; s<2; s++)
        {
            if (s== ASK)
            {
                levels += ",";
            }

            levels += "[";
            int n = 0;
            int found = 0;
            for (Level* level=book.best(s, nullptr); level&&(n < 20 || found<open[s]); level= book.best(s, level))
            {
                if (n < 20)
                {
                    if (n > 0)
                        { levels += ","; }

                    snprintf(buf, sizeof buf, "{\"px\":\"%.1f\",\"sz\":\"%.5f\",\"n\":%d}",
                             level->px / (double)PX_SCALE, level->total/ (double)SZ_SCALE, level->count);
                    levels+=buf;
                }

                n++;
                for (Order* x = level->head; x && found<open[s]; x = x->next)
                {
                    if (x->agent)
                    {
                        snprintf(buf, sizeof buf, ",{\"oid\":%llu,\"side\":\"%c\",\"limitPx\":\"%.1f\",\"sz\":\"%.5f\"}",
                                 (unsigned long long)x->oid, "BA"[s], x->px / (double)PX_SCALE, x->sz/ (double)SZ_SCALE);
                        mine += buf;
                        found++;
                    }

                }

            }
            levels += "]";
        }

        Level* bid=book.best(BID, nullptr);
        Level* ask = book.best(ASK, nullptr);
        double mid = 0;
        if (bid && ask)
        {
            mid = (bid->px + ask->px) / (2.0 * PX_SCALE);
        }

        double equity = account.realized - account.fees + (mid-account.entry) * account.pos/ SZ_SCALE;
        double position= account.pos / (double)SZ_SCALE; 
        double reward=equity - account.equity- penalty*position*position*step_ms / 1000.0;
        account.equity = equity; 

        snprintf(buf, sizeof buf, "{\"channel\":\"%s\",\"step\":%d,\"time\":%llu,\"mid\":%.2f,\"reward\":%.6f,"
                 "\"account\":{\"position\":\"%.5f\",\"entryPx\":%.2f,\"realizedPnl\":%.6f,\"fees\":%.6f,\"equity\":%.6f},\"levels\":[",
                 channel.c_str(), step, (unsigned long long)time, mid, reward, position, account.entry, account.realized, account.fees, equity);

        // tape and mine have a comma before every entry, so drop the first one
        if (!tape.empty())
            { tape.erase(0, 1); }

        if (!mine.empty())
            { mine.erase(0, 1); }

        std::string result = buf+ levels + "],\"trades\":[" + tape + "],\"openOrders\":[" + mine + "],\"responses\":[" + responses + "]}";
        tape.clear();
        return result;
    } 

 private: 
    std::unordered_map<uint64_t, int64_t> taken; //oid to size agent took FROM THE REAL ORDER
    std::vector<uint64_t> resting; // agent orders still ini book 
    uint64_t next_oid = 1000000000000000ULL;// discrepancy from real oids ~6e11 
 
    // w is {b, p, s, t {"limit": {"tif": ...}}} (sub dicts)
    std::string order(const Json& w, uint64_t oid) 
    { // SLOP ITS OVER 
        std::string tif_name = w["t"]["limit"]["tif"].s;
        int tif = GTC;
        if (tif_name == "Ioc")
        {
            tif= IOC;
        } else
        if (tif_name == "Alo")
        {
            tif = ALO;
        }

        int side=ASK;
        if (w["b"].b)
            { side=BID; }

        int64_t px = llround(strtod(w["p"].s.c_str(), nullptr)* PX_SCALE);
        int64_t sz=llround(strtod(w["s"].s.c_str(), nullptr)*SZ_SCALE);
        Order* old = nullptr;
        if (oid)
        {
            old=book.find(oid);
        }

        Level* opposite = book.best(1 - side, nullptr); 
        if (oid && (!old|| !old->agent))
            { return "{\"error\":\"Cannot modify canceled or filled order.\"}"; }

        if (px<= 0 || sz <= 0) 
            { return "{\"error\":\"Order has invalid size or price.\"}"; }

        if (tif == ALO && opposite && ((side == BID && opposite->px<= px)||(side== ASK&&opposite->px>=px))) 
            { return "{\"error\":\"Post only order would have immediately matched.\"}"; }

        if (old && side== old->side&&px==old->px&& sz <= old->sz)
        {
            book.resize(old, sz);
            return "\"success\""; 
        }

        if (old)
        {
            book.remove(old);
        } else
        {
            oid=next_oid;
            next_oid++;
            resting.push_back(oid);
        }

        account.orders++;
        int64_t filled = 0;
        if (tif != ALO) 
        {
            filled=match(true, side, px, sz, 0);
        }
 
        if (tif == IOC&&filled== 0)
            { return "{\"error\":\"Order could not immediately match against any resting orders.\"}"; }

        char buf[100];
        snprintf(buf, sizeof buf, "{\"filled\":{\"totalSz\":\"%.5f\",\"oid\":%llu}}", filled / (double)SZ_SCALE, (unsigned long long)oid);
        std::string result= buf;
        if (filled<sz&& tif!=IOC)
        {
            book.add(oid, side, px, sz- filled, true, nullptr);
            result = "{\"resting\":{\"oid\":" + std::to_string(oid) + "}}";
        } 

        if (old)
            { return "\"success\""; } 
        return result; 
    }

    
    
    void record_fill(int side, int64_t px, int64_t sz, bool taker)
    {
        double price=px/ (double)PX_SCALE;
        int64_t signed_size= sz;
        if (side == ASK)
            { signed_size = -sz; }

        int64_t held_size= std::llabs(account.pos);
        if (account.pos==0|| (account.pos > 0)== (signed_size > 0))
        {
            account.entry= (account.entry * held_size+price * sz)/ (held_size+sz);
        } else
        { 
            // reduce old position or flip
            double direction = 1;
            if (account.pos < 0)
                { direction = -1; } 

            account.realized+=(price - account.entry)* std::min(sz, held_size)/ SZ_SCALE * direction;
            if (sz>held_size)
            {
                account.entry=price;
            }

        } 

        account.pos += signed_size;
        double fee= MAKER_FEE;
        if (taker)
        { 
            fee=TAKER_FEE;
            account.taker_fills++;
        } else 
        {
            account.maker_fills++;
        }

        account.fees += price* sz / SZ_SCALE* fee;
    }


    
 
    int64_t match(bool agent, int side, int64_t px, int64_t sz, uint64_t stop_oid)
    {
        std::vector<Fill> makers;
        int64_t reachable = 0;
        bool stopped = false; 
        for (Level* level = book.best(1 - side, nullptr); level && reachable<sz && !stopped; level= book.best(1-side, level)) 
        {
            if ((side == BID && level->px > px)||(side == ASK && level->px< px))
                { break; }

            for (Order* maker=level->head; maker && reachable< sz&&!stopped; maker=maker->next) 
            {   // YUHHHHHHHHHHHHHHH
                stopped = maker->oid == stop_oid;
                if ((agent||maker->agent)&&maker->sz > 0) 
                { 
                    int64_t quantity= std::min(sz-reachable, maker->sz); 
                    makers.push_back({maker, quantity}); 
                    reachable+=quantity;
                } 
 
            }  
 
        }

        char buf[100]; 
        for (const Fill& fill : makers)
        {
            Order* maker = fill.order;
            snprintf(buf, sizeof buf, ",{\"px\":\"%.1f\",\"sz\":\"%.5f\",\"side\":\"%c\"}",
                     maker->px / (double)PX_SCALE, fill.size/ (double)SZ_SCALE, "BA"[side]);
            tape += buf;
            if (maker->agent)
            {
                record_fill(maker->side, maker->px, fill.size, false);
            } else
            {
                taken[maker->oid]+= fill.size;
            }
 
            if (agent)
            { 
                record_fill(side, maker->px, fill.size, true);
            }

            if (fill.size<maker->sz) 
            {
                book.resize(maker, maker->sz - fill.size);
            } else  
            {
                book.remove(maker);  
            }
        }
        return reachable; 
    } 
};
