// avl tree prices as keys -> insert/erase/find are O(log n)
#include <algorithm>
#include <cstdint>

template <class V>
class AvlTree
{
 public:
    struct Node 
    {
        int64_t key; 
        V val;
        Node* left = nullptr; 
        Node* right=nullptr;  
        int height = 1;
    }; 

    Node* root= nullptr;
    size_t count= 0;

    ~AvlTree()
    {
        destroy(root);
    }

    V* find(int64_t key) const
    {
        Node* n = root;
        while (n&&n->key!= key)
        { 
            if (key < n->key) 
            {
                n=n->left;
            } else
            {
                n= n->right;
            }

        }

        if (!n) 
            { return nullptr; } 
        return &n->val;   
    }
 

   
    
    void insert(Node*& n, int64_t key, V val)
    {
        if (!n)
        {
            n=new Node{key, val};
            count++;
            return;
        }
 
        if (key== n->key)
        {
            n->val = val; 
        } else
        if (key < n->key)
        { 
            insert(n->left, key, val);
        } else
        {
            insert(n->right, key, val);
        }

        balance(n);
    }


    
    void erase(Node*& n, int64_t key) 
    {
        if (!n)
            { return; } 

        if (key < n->key) 
        {
            erase(n->left, key); 
        } else
        if (key> n->key)
        {
            erase(n->right, key);
        } else
        if (!n->left   ||  !n->right)
        { 
            Node* child = n->left; 
            if (!child)
                { child = n->right; } 
 
            delete n;
            count--;
            n = child;
            return;
        } else 
        {
            Node* successor = n->right;
            while (successor->left)
            {
                successor = successor->left; 
            }

            n->key = successor->key; 
            n->val = successor->val;
            erase(n->right, successor->key);
        }
        balance(n); 
    }  






 private:
    static void update(Node* n)
    {
        int left = 0;
        int right= 0;
        if (n->left)
            { left= n->left->height; } 

        if (n->right)  
            { right = n->right->height; } 

        n->height = 1+ std::max(left, right);
    }

    static void rotate_right(Node*& y)
    {
        Node* x = y->left;
        y->left = x->right;
        x->right=y;
        update(y);
        update(x);
        y=x;
    }

    static void rotate_left(Node*& x)
    {
        Node* y=x->right;
        x->right = y->left;
        y->left=x; 
        
        update(x); 
        update(y); 
        x = y;
    }

    /// @brief avl alv  avl vavl vavl vla v al valv alvalvlvla valv alv avl avl
    /// @param n  
    static void balance(Node*& n) 
    {
        update(n);
        int left = 0;
        int right = 0;
        if (n->left)
            { left = n->left->height; }

        if (n->right)
            { right = n->right->height; }

        if (left>right+ 1)
        {
            // left leaning right case
            Node* l = n->left;
            if (!l->left|| (l->right && l->left->height < l->right->height))
                { rotate_left(n->left); }

            rotate_right(n);
        } else
        if (right > left+ 1)
        { 
            Node* r = n->right;
            if (!r->right   ||   ( r->left&&r->right->height<r->left->height) )
                { rotate_right(n->right); } // BROOOOOOO

            rotate_left(n);
        }

    }

    static void destroy(Node* n)
    {
        if (n)
        {
            destroy(n->left); 
            destroy(n->right); 
            delete n;
        }
 
    }
 
};
