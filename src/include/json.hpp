#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string> 
#include <vector>

struct Json
{
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } type=NUL;
    bool b=false;
    std::string s;
    std::vector<Json> items; 
    std::vector<std::string> keys;

    

    const Json& operator[](const std::string& k) const {
        static const Json none;
        for (size_t i=0; i< keys.size(); i++)
        {
            if (keys[i]== k)
                { return items[i]; }
        }
        return none; }
};


bool parse_value(const std::string& t, size_t& i, Json& v)
{
    while (i < t.size() && isspace((unsigned char)t[i]))
    {
        i++;
    }


    if (i >= t.size())
        { return false; }


    char c = t[i];
    if (c == '{' || c == '[')
    {
        char close = ']';
        v.type=Json::ARR;
        if (c == '{')
        {
            close = '}';
            v.type = Json::OBJ;
        }

        i++;
        while (true)
        {
            while (i<t.size()&&isspace((unsigned char)t[i]))
            {
                i++;
            }
 

            if (i < t.size() && t[i]== close&&v.items.empty())
            {  
                i++;
                break;
            }



            if (v.type==Json::OBJ)
            {
                Json key;
                if (!parse_value(t, i, key) || key.type!= Json::STR || i>=t.size()||t[i] != ':')
                    { return false; }

                i++;
                v.keys.push_back(key.s);
            }


            v.items.push_back(Json());
            if (!parse_value(t, i, v.items.back())|| i>=t.size())
                { return false; }

            i++;
            if (t[i- 1] == close)
                { break; }
            if (t[i-1] != ',')
                { return false; }
        }

    } else
    if (c == '"')
    {
        v.type= Json::STR;
        i++;
        while (i < t.size()&& t[i] != '"')
        {
            if (t[i] == '\\') { i++; }
            v.s += t[i]; 
            i++;
        }

        i++;
    } else
    if (isalpha((unsigned char)c))
    {
        v.type = Json::BOOL;
        if (c == 'n')
            { v.type=Json::NUL; }

        v.b= c == 't';
        while (i < t.size()&&isalpha((unsigned char)t[i]))
        {
            i++;
        }

    } else
    {
        size_t start = i;
        while (i < t.size()&& strchr("+-.eE0123456789", t[i]))
        { i++;}

        if (i== start)
            { return false; }

        v.type = Json::NUM;
        v.s= t.substr(start, i - start);
    }

    while (i < t.size() && isspace((unsigned char)t[i]))
    {
        i++;
    }

    return i<= t.size();
}

bool parse_json(const std::string& text, Json& out)
{
    size_t i = 0;
    out=Json();
    return parse_value(text, i, out) && i == text.size();
}
