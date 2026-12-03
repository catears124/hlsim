#include <ctime>
#include <winsock2.h>
#include "include/exchange.hpp"

struct Client
{
    SOCKET sock;
    std::string name;
    std::string buffer;
    std::string responses;
    


    
    void send_line(std::string msg)
    {
        msg += "\n";
        size_t sent = 0;
        
        while (sent < msg.size()) 
        {
            int n = send(sock, msg.data()+sent, (int)(msg.size()-sent), 0); 
            if (n<= 0) { return; } 
             
            sent += n;
        }

    }




    
    std::string read_line()
    {
        while (buffer.find('\n')==std::string::npos)
        {
            char tmp[65536];
            int n= recv(sock, tmp, sizeof tmp, 0);
            if (n <= 0)
                { return ""; }
            buffer.append(tmp, n);
        }

        size_t newline    = buffer.find('\n');
        std::string line  =buffer.substr(0, newline);
        
        buffer.erase(0, newline + 1);
        
        return line;
    }

};


// EVIL EVIL VEIVL 
std::string accounts_json(std::vector<Exchange>& ex, std::vector<Client>& agents)
{
    std::string result = "[";
    for (size_t i = 0; i< agents.size(); i++)
    {
        const Account& a= ex[i].account;
        char buf[400];
        snprintf(buf, sizeof buf,
                 "{\"name\":\"%s\",\"position\":%.5f,\"entry\":%.2f,\"realized\":%.6f,\"fees\":%.6f,\"equity\":%.6f,\"maker_fills\":%ld,"
                 "\"taker_fills\":%ld,\"orders\":%ld,\"cancels\":%ld,\"rejects\":%ld}",
                 agents[i].name.c_str(), a.pos/ (double)SZ_SCALE, a.entry, a.realized, a.fees, a.equity,
                 a.maker_fills, a.taker_fills, a.orders, a.cancels, a.rejects);
        if (i > 0)
        {
            result += ",";
        }

        result+=buf;
    }

    return result + "]";
}





int main(int argc, char** argv)
{
    std::vector<std::string> l4_files;
    std::vector<std::string> trade_files;
    int n_agents=0;
    int port = 7777;
    uint64_t step_ms = 1000;
    double penalty=1.0;  // inventory penalty
    bool feed = false;
    for (int i= 1; i < argc; i++)
    {
        std::string option= argv[i];
        if (option == "--feed")
        {
            feed=true;
            continue;
        }

        if (i + 1>=argc)
            { break; }

        std::string value= argv[i+1];
        i++;
        if (option == "--l4")
        {
            l4_files.push_back(value);
        } else
        if (option == "--trades")
        {
            trade_files.push_back(value);
        } else
        if (option == "--agents")
        {
            n_agents = atoi(value.c_str());
        } else
        if (option == "--port")
        {
            port = atoi(value.c_str());
        } else
        if (option == "--step-ms")
        {
            step_ms=atoll(value.c_str());
        } else
        if (option == "--lambda")
        {
            penalty= atof(value.c_str());
        }

    }

    std::vector<Trade> trades;
    L4Reader reader(l4_files);
    if (n_agents<1 || !load_trades(trade_files, trades)||!reader.begin())
    {
        fprintf(stderr, "need --agents N and readable --l4 and --trades files\n");
        return 2;
    }

    std::vector<Exchange> ex(n_agents);
    for (Exchange& e : ex)
    {
        load_snapshot(e.book, reader.first_checkpoint);
    }

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET listener=socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr = {};

    addr.sin_family = AF_INET;
    addr.sin_port=htons(port);
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);


    if (bind(listener, (sockaddr*)&addr, sizeof addr)!= 0 || listen(listener, 16)!= 0)
    {
        fprintf(stderr, "can't listen on port %d\n", port);
        return 1;
    }




    std::vector<Client> agents;
    while ((int)agents.size()<n_agents)
    {
        Client c;
        c.sock = accept(listener, nullptr, nullptr);
        Json hello;
        bool ok = parse_json(c.read_line(), hello);
        c.name = hello["name"].s;
        if (!ok||c.name.empty()||c.name.find_first_of("\"\\") != std::string::npos)
        {
            closesocket(c.sock);
            continue;
        }

        size_t at= 0;
        while (at<agents.size()&&agents[at].name<c.name)
                { at++; }

        agents.insert(agents.begin()+ at, c);
    }

    closesocket(listener);
    for (Client& c : agents)
    {
        c.send_line("{\"channel\":\"start\",\"coin\":\"BTC\",\"stepMs\":" + std::to_string(step_ms) + "}");
    }

    clock_t started = clock();

    int step = 0;
    uint64_t next_step = reader.start_time;
    uint64_t block= 0;
    size_t next_trade= 0;
    bool last=false;
    Diff d;


    while (true)
    {
        last = !reader.next(d);
        if (next_step==0)
        {
            next_step= d.time; 
        }

        if (last)
        {
            d.time= next_step;  // NO DATA!!! FREAK OUT!!! 
        }

        //act at step boundaries 
        while (d.time >= next_step)
        {
            step++;
            std::string channel = "step";
            if (last)
                { channel = "end"; }

            std::string market;
            for (size_t i = 0; i < agents.size(); i++)
            {
                std::string obs = ex[i].observation(channel, step, next_step, agents[i].responses, penalty, step_ms);
                agents[i].send_line(obs);
                agents[i].responses.clear();
                if (i == 0)
                    { market=obs; }
            }

            for (size_t i= 0; i<agents.size()&& !last; i++)
            {
                Json reply;
                parse_json(agents[i].read_line(), reply);
                for (const Json& action : reply["actions"].items)
                {
                    if (!agents[i].responses.empty())
                        { agents[i].responses += ","; }

                    agents[i].responses+=ex[i].act(action);
                }

            }

            if (feed)
            {
                printf("{\"type\":\"step\",\"market\":%s,\"agents\":%s}\n", market.c_str(), accounts_json(ex, agents).c_str());
                fflush(stdout);
            }
            next_step += step_ms;
        }



        if (last)
            { break; }

        // new block trades happened before  book change
        if (d.block != block)
        {
            block = d.block;
            while (next_trade< trades.size() && trades[next_trade].time <= d.time)
            {
                for (Exchange& e : ex) {e.on_trade(trades[next_trade]);}
                next_trade++;
            }
        }
        for (Exchange& e : ex)
            { e.on_diff(d); }

    }

    bool ok= reader.ok&& ex[0].problems == 0;
    printf("{\"type\":\"summary\",\"ok\":%d,\"problems\":%ld,\"steps\":%d,\"seconds\":%.3f,\"agents\":%s}\n",
           ok, ex[0].problems, step, (clock() - started) / (double)CLOCKS_PER_SEC, accounts_json(ex, agents).c_str());
    
    
    for (Client& c : agents) { closesocket(c.sock);}

    if (ok)
        { return 0; }
    return 1;
}
