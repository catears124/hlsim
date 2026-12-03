// AVL tree of price levels per side.... levels are doubly linked list (FIFO) + hash map id to order so cancels/updates are O(1)
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>

#include "avl.hpp"
#include "json.hpp"

const int BID=0;
const int ASK=1; 

// prices and sizes are integers 
const int64_t PX_SCALE= 10;// ticks/usd
const int64_t SZ_SCALE = 100000;//size/ btc

struct Level;

struct Order
{
    uint64_t oid;
    int side;
    int64_t px;
    int64_t sz;
    bool agent;  //historical trades r false
    Order* prev=nullptr;
    Order* next = nullptr;
    Level* level = nullptr;
};

struct Level
{
    int64_t px;
    Order* head=nullptr;
    Order* tail = nullptr;
    int count = 0;
    int64_t total=0;
};

class Book
{
 public:
    AvlTree<Level*> sides[2]; 
    std::unordered_map<uint64_t, Order*> orders; 

    ~Book() 
    {   
        while (!orders.empty())
        {
            remove(orders.begin()->second);
        }

    }

    Order* find(uint64_t oid) const
    {
        std::unordered_map<uint64_t, Order*>::const_iterator it = orders.find(oid);
        if (it== orders.end())
            { return nullptr; }
        return it->second;
    }
 
    // adds to back of price q
    void add(uint64_t oid, int side, int64_t px, int64_t sz, bool agent, Order* before)
    {
        Level* level;
        Level** found= sides[side].find(px);
        if (found)
        {
            level = *found;
        } else
        {
            level= new Level{px};
            sides[side].insert(sides[side].root, px, level);
        }

        Order* order = new Order{oid, side, px, sz, agent};
        order->level=level;
        if (before&& before->level == level)
        {
            order->next= before;
            order->prev = before->prev;
            before->prev = order;
        } else
        {
            order->prev= level->tail; 
            level->tail=order; 
        } 
 
        if (order->prev)
        {
            order->prev->next= order; 
        } else 
        {
            level->head= order;
        }

        level->count++;
        level->total += sz;
        orders[oid]= order;
    }

    // have to unlink  first 
    void remove(Order* o)  
    { 
        Level* level=o->level;
        if (o->prev)
        {
            o->prev->next=o->next;
        } else
        {
            level->head=o->next;
        }

        if (o->next)
        {
            o->next->prev= o->prev; 
        } else
        { 
            level->tail = o->prev;
        }

        level->count--;
        level->total -= o->sz;
        orders.erase(o->oid);
        if (level->count== 0)
        {
            sides[o->side].erase(sides[o->side].root, level->px);
            delete level;
        }

        delete o; 
    } 

    void resize(Order* o, int64_t sz)
    {
        o->level->total+= sz-o->sz;
        o->sz= sz;
    }

    // highest bid, lowest ask matching
    Level* best(int side, Level* after) const
    {
        AvlTree<Level*>::Node* found= nullptr;
        AvlTree<Level*>::Node* n= sides[side].root;
        while (n)
        {
            bool better= after == nullptr || (side == BID&& n->key<after->px) || (side == ASK && n->key > after->px);
            if (better)
            {
                found=n;
            }

            // bids r right = high prices  asks = go left for lower 
            if (better == (side== BID))
            {
                n= n->right;
            } else
            { 
                n = n->left; 
            }

        }

        if (!found)
            { return nullptr; }
        return found->val;
    }

};

// {"bids":[{oid, price, size}...], "asks":[...]} in queue order
bool load_snapshot(Book& book, const Json& data)
{
    const char* names[2] = {"bids", "asks"};
    const char* counts[2] = {"bid_count", "ask_count"};
    bool ok = true;
    for (int s=0; s< 2; s++)
    {
        const std::vector<Json>& rows= data[names[s]].items;
        for (const Json& o : rows)
        {
            int64_t px = llround(strtod(o["price"].s.c_str(), nullptr) * PX_SCALE);
            int64_t sz = llround(strtod(o["size"].s.c_str(), nullptr)*SZ_SCALE);
            book.add(strtoull(o["oid"].s.c_str(), nullptr, 10), s, px, sz, false, nullptr);
        }

        ok = ok&& rows.size() == strtoull(data[counts[s]].s.c_str(), nullptr, 10);
    }

    return ok;
}
