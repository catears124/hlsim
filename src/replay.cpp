// prints JSON FROM rebuilt  book of  LL4 files with ground truth  final snapshot
#include <ctime>
#include "include/exchange.hpp"

int main(int argc, char** argv) 
{ 
    std::vector<std::string> files; 
    std::string final_path;
    for (int i = 1; i < argc; i++) 
    {
        std::string argument = argv[i]; 
        if (argument == "--final" && i+1 < argc) 
        {
            final_path= argv[i+1]; 
            i++;
        } else 
        {
            files.push_back(argument);
        }

    }

    L4Reader reader(files);
    Exchange e; 
    
    if (files.empty() || !reader.begin())
    {
        fprintf(stderr, "no checkpoint found\n"); 
        return 2;
    }


    bool ok = load_snapshot(e.book, reader.first_checkpoint);
    clock_t started= clock();
    Diff diff;
    while (reader.next(diff))
    {
        e.on_diff(diff);
    }

    double secs=(clock() - started)/(double)CLOCKS_PER_SEC;

     
    std::string final_result = "not checked"; 
    if (!final_path.empty())
    { 
        LineReader in(final_path);
        std::string line;
        std::string text;
        while (in.f&&in.next(line))
        {
            text+=line;
        }

        Json final_json;
        Exchange expected;
        bool same = parse_json(text, final_json)&& load_snapshot(expected.book, final_json["data"]); 
        same = same&& strtoull(final_json["data"]["last_block_number"].s.c_str(), nullptr, 10)==reader.last_block;
        for (int s = 0; s < 2 && same; s++) 
        {
            Level* a=e.book.best(s, nullptr); 
            Level* b=expected.book.best(s, nullptr);
            while (a&&b && same)
            { 
                Order* x = a->head;
                Order* y = b->head;
                while (x && y && x->oid == y->oid && x->px==y->px&& x->sz == y->sz)
                {
                    x = x->next; 
                    y = y->next;
                } 

                same = x == nullptr && y == nullptr; 
                a = e.book.best(s, a);
                b= expected.book.best(s, b); 
            }

            same = same&&a== nullptr&&b == nullptr; 
        }
 
        final_result = "mismatch";
        if (same)  { final_result = "exact match"; }
    }

    ok=ok&&reader.ok && e.problems == 0 && final_result != "mismatch";

    
    int height[2] = {0, 0};
    for (int s = 0; s<2; s++)
    {
        if (e.book.sides[s].root)
            { height[s] = e.book.sides[s].root->height; }
    }

    printf("{\"ok\":%d,\"diffs\":%ld,\"priority_insertions\":%ld,\"seconds\":%.3f,\"problems\":%ld,\"orders\":%zu,"
           "\"bid_levels\":%zu,\"ask_levels\":%zu,\"bid_height\":%d,\"ask_height\":%d,\"final_checkpoint\":\"%s\"}\n",
           ok, e.diffs, e.priority, secs, e.problems, e.book.orders.size(), e.book.sides[BID].count,
           e.book.sides[ASK].count, height[BID], height[ASK], final_result.c_str());
    if (ok)
        { return 0; }
    return 1;
}
