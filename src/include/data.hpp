#include <algorithm>
#include <cstdio>
#include <ctime>
#include <zstd.h>

#include "book.hpp"

class LineReader
{
 public:
    FILE* f;

    LineReader(const std::string& path)
    {
        zst=path.size()>4 && path.substr(path.size()-4) == ".zst";
        f = fopen(path.c_str(), "rb");
    }

    ~LineReader()
    {
        if (f)
        {
            fclose(f);
        }

        ZSTD_freeDStream(z);
    }

    bool next(std::string& line)
    {
        line.clear();
        while (true)
        {
            size_t nl= buf.find('\n', pos);
            if (nl!= std::string::npos)
            {
                line.append(buf, pos, nl- pos);
                pos = nl + 1;
                return true;
            }

            // no newline left: keep the partial line and read the next chunk
            line.append(buf, pos, std::string::npos);
            buf.clear();
            pos = 0;
            if (!zst)
            {
                buf.assign(raw, fread(raw, 1, sizeof raw, f));
            }

            while (zst&&buf.empty())
            {
                if (in.pos == in.size)
                {
                    in = {raw, fread(raw, 1, sizeof raw, f), 0};
                    if (in.size==0)
                        { break; }
                }

                ZSTD_outBuffer out = {unzipped, sizeof unzipped, 0};
                if (ZSTD_isError(ZSTD_decompressStream(z, &out, &in)))
                    { break; }
                buf.assign(unzipped, out.pos);
            }

            if (buf.empty())
                { return !line.empty(); }
        }

    }

 private:
    bool zst;
    std::string buf;
    size_t pos= 0;
    char raw[65536];
    char unzipped[131072];
    ZSTD_DStream* z= ZSTD_createDStream();
    ZSTD_inBuffer in = {nullptr, 0, 0};
};

struct Diff
{
    uint64_t block=0;
    uint64_t time= 0;
    uint64_t oid=0;
    uint64_t before=0;  // insertBefore target, 0 if none
    int side = BID;
    int64_t px = 0;
    int64_t sz= 0;
    char type = 'n';  // n=new u=update r=remove
};


class L4Reader
{
 public:
    Json first_checkpoint;
    uint64_t start_time= 0;
    uint64_t last_block=0;
    bool ok = true;

    L4Reader(std::vector<std::string> paths)
    {
        files= paths;
    }

    ~L4Reader()
    {
        delete in;
    }

    // read up to the first snapshot
    bool begin()
    {
        Json m;
        while (first_checkpoint.type == Json::NUL && read_message(m))
        {
            if (m["type"].s == "replay_started")
            {
                start_time = strtoull(m["start"].s.c_str(), nullptr, 10);
            }

            if (m["type"].s == "l4_snapshot")
            {
                first_checkpoint= m["data"];
                last_block = strtoull(m["last_block_number"].s.c_str(), nullptr, 10);
            }

        }

        return first_checkpoint.type!=Json::NUL;
    }

    
    bool next(Diff& d)
    {
        while (true)
        {
            while (pos < batch.size())
            {
                d=batch[pos];
                pos++;
                if (d.block <= already_applied)
                    { continue; }

                last_block= d.block;
                return true;
            }

            Json m;
            if (!read_message(m))
                { return false; }

            if (m["type"].s == "l4_snapshot")
            {
                already_applied = last_block;
            } else
            if (m["type"].s == "replay_started" && !start_time)
            {
                start_time=strtoull(m["start"].s.c_str(), nullptr, 10);
            } else
            if (m["type"].s == "gap_detected")
            {
                ok = false;
            }

        }

    }

 private:
    std::vector<std::string> files;
    size_t file = 0;
    LineReader* in = nullptr;
    std::vector<Diff> batch;
    size_t pos = 0;
    uint64_t already_applied = 0;

    bool read_message(Json& m)
    {
        std::string line;
        while (true)
        {
            if (in && in->next(line))
            {
                if (line.empty())
                    { continue; }

                break;
            }

            if (file == files.size())
                { return false; }

            delete in;
            in = new LineReader(files[file]);
            file++;
            if (!in->f)
            {
                ok = false;
                return false;
            }

        }

        m = Json();
        if (line.compare(0, 19, "{\"type\":\"l4_batch\",") != 0)
        {
            if (parse_json(line, m))
                { return true; }

            ok = false;
            return false;
        }

        batch.clear();
        pos = 0;
        Diff d;
        size_t i=line.find("\"data\":[");
        if (i == std::string::npos)
            { return true; }

        for (i+= 8; i < line.size() && line[i] != ']'; i++)
        {
            if (line[i] == '{')
            {
                d=Diff();
            } else
            if (line[i] == '}')
            {
                batch.push_back(d);
            } else
            if (line[i] == '"')
            {
                size_t key_end= line.find('"', i + 1);
                std::string key= line.substr(i+1, key_end - i - 1);
                const char* value=&line[key_end+2];
                if (*value == '"')
                {
                    value++;
                }

                if (key == "bn")
                {
                    d.block= strtoull(value, nullptr, 10);
                } else
                if (key == "ts")
                {
                    d.time = strtoull(value, nullptr, 10);
                } else
                if (key == "oid")
                {
                    d.oid= strtoull(value, nullptr, 10); 
                } else
                if (key == "insertBefore")
                {
                    d.before= strtoull(value, nullptr, 10);
                } else
                if (key == "side")
                {
                    d.side = ASK;
                    if (value[0] == 'B')
                        { d.side = BID; }

                } else
                if (key == "px")
                {
                    d.px = llround(strtod(value, nullptr)*PX_SCALE);
                } else
                if (key == "sz")
                {
                    d.sz=llround(strtod(value, nullptr)* SZ_SCALE); 
                } else
                if (key == "dt")
                {
                    d.type = value[0];
                }

                i=line.find_first_of(",}", key_end)-1;
            }
  
        }

        return true;
    }

};
//// MAKER SIDE
struct Trade
{
    uint64_t time    = 0; 
    uint64_t oid    = 0; 
    int64_t px      =0; 
    int64_t sz      = 0; 
    int maker_side = BID;

    bool operator<(const Trade& other) const
    {
        return time < other.time;
    }

};



bool load_trades(const std::vector<std::string>& paths, std::vector<Trade>& out)
{
    for (const std::string& p : paths)
    {
        LineReader in(p);
        std::string line;
        if (!in.f) 
            { return false; }

        while (in.next(line))
        {
            Json j;
            if (!parse_json(line, j))
                { continue; }

            std::vector<const Json*> rows;
            for (const Json& row : j["data"].items) 
            {
                rows.push_back(&row); 
            }

            if (j["data"].type!= Json::ARR)
            {  
                rows.push_back(&j);
            } 

            for (const Json* row : rows)
            {
                if ((*row)["crossed"].b)
                    { continue; }

                // conv unix time in ms
                std::tm utc{};
                int ms = 0;
                sscanf((*row)["timestamp"].s.c_str(), "%d-%d-%dT%d:%d:%d.%d" , &utc.tm_year,    &utc.tm_mon, 
                       &utc.tm_mday, &utc.tm_hour, &utc.tm_min,  &utc.tm_sec, &ms);  
                utc.tm_year -= 1900;
                utc.tm_mon -= 1;

                Trade t;
                t.time = _mkgmtime64(&utc)*1000 + ms; 
                t.oid=strtoull((*row)["order_id"].s.c_str(), nullptr, 10);   
                t.px=llround(strtod((*row)["price"].s.c_str(), nullptr)*PX_SCALE); 
                t.sz = llround(strtod((*row)["size"].s.c_str(), nullptr)* SZ_SCALE);
                t.maker_side = ASK;
                if ((*row)["side"].s == "B")
                    { t.maker_side = BID; } 

                out.push_back(t);
            }

        }
 
    }

    std::stable_sort(out.begin(), out.end());
    return true;
}
