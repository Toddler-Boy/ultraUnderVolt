#pragma once

#include <oleauto.h>

template <typename T>
class ComPtr
{
public:
    ComPtr() = default;
    ComPtr (const ComPtr&) = delete;
    ComPtr& operator= (const ComPtr&) = delete;
    ~ComPtr() { reset(); }

    void reset()
    {
        if (ptr != nullptr)
        {
            ptr->Release();
            ptr = nullptr;
        }
    }

    T** put()
    {
        reset();
        return &ptr;
    }

    T* get() const { return ptr; }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }

private:
    T* ptr = nullptr;
};

class Bstr
{
public:
    explicit Bstr (const wchar_t* const text) : value (SysAllocString (text)) {}
    Bstr (const Bstr&) = delete;
    Bstr& operator= (const Bstr&) = delete;
    ~Bstr() { SysFreeString (value); }

    operator BSTR() const { return value; }

private:
    BSTR value;
};
