// Copyright (C) 2020-2021 Primate Labs Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//    * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//    * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//    * Neither the names of the copyright holders nor the names of their
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "url.h"

#include <sstream>
#include <algorithm>
#include "codepoint.h"
#include "url_path.h"
#include <iomanip>

namespace yurba::html
{
    // A port that is the scheme's own is not part of the URL (URL Standard): https://www.bing.com:443/ is
    // https://www.bing.com/. bing.com redirects to the first form, and a page kept under it had another origin
    // than its own resources. Returns how many characters went.
    static size_t drop_default_port(const std::string& scheme, std::string& authority)
    {
        const char* port = nullptr;
        std::string s    = scheme;
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char) tolower(c); });
        if(s == "http" || s == "ws") port = "80";
        else if(s == "https" || s == "wss") port = "443";
        else return 0;
        size_t colon = authority.rfind(':');
        if(colon == std::string::npos) return 0;
        // inside an IPv6 literal or the user's part
        if(authority.find_first_of("]@", colon) != std::string::npos) return 0;
        std::string given = authority.substr(colon + 1);
        size_t      zeros = 0;
        while(zeros < given.size() && given[zeros] == '0') zeros++;
        if(!given.empty() && given.compare(zeros, std::string::npos, port) != 0) return 0;
        size_t gone = authority.size() - colon;
        authority.erase(colon);
        return gone;
    }

    url::url(const std::string& str) :
        str_(str)
    {
        std::string tmp = str_;

        size_t offset = tmp.find(':');
        if(offset != std::string::npos)
        {
            bool valid_scheme = true;
            for(size_t i = 0; i < offset; i++)
            {
                if(!is_url_scheme_codepoint(tmp[i]))
                {
                    valid_scheme = false;
                    break;
                }
            }
            if(valid_scheme)
            {
                scheme_ = tmp.substr(0, offset);
                tmp     = tmp.substr(offset + 1);
            }
        }

        if(tmp.size() >= 2 && tmp[0] == '/' && tmp[1] == '/')
        {
            tmp        = tmp.substr(2);
            offset     = tmp.size();
            offset     = std::min(offset, tmp.find('/'));
            offset     = std::min(offset, tmp.find('?'));
            offset     = std::min(offset, tmp.find('#'));
            authority_ = tmp.substr(0, offset);
            tmp        = tmp.substr(offset);
            if(size_t gone = drop_default_port(scheme_, authority_))
            {
                str_.erase(str_.size() - tmp.size() - gone, gone);
            }
        }

        offset = tmp.find('#');
        if(offset != std::string::npos)
        {
            fragment_ = tmp.substr(offset + 1);
            tmp       = tmp.substr(0, offset);
        }

        offset = tmp.find('?');
        if(offset != std::string::npos)
        {
            query_ = tmp.substr(offset + 1);
            tmp    = tmp.substr(0, offset);
        }

        path_ = tmp;
    }

    url::url(const std::string& scheme, const std::string& authority, const std::string& path, const std::string& query,
             const std::string& fragment) :
        scheme_(scheme),
        authority_(authority),
        path_(path),
        query_(query),
        fragment_(fragment)
    {
        drop_default_port(scheme_, authority_);
        std::stringstream tss;

        if(!scheme_.empty())
        {
            tss << scheme_ << ":";
        }
        if(!authority_.empty())
        {
            tss << "//" << authority_;
        }
        if(!path_.empty())
        {
            tss << path_;
        }
        if(!query_.empty())
        {
            tss << "?" << query_;
        }
        if(!fragment_.empty())
        {
            tss << "#" << fragment_;
        }
        str_ = tss.str();
    }

    std::string url::encode(const std::string& str)
    {
        std::ostringstream encoded;
        encoded << std::hex << std::uppercase;

        for(unsigned char c : str)
        {
            if(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            {
                encoded << c;
            } else
            {
                encoded << '%' << std::setw(2) << static_cast<int>(c);
            }
        }

        return encoded.str();
    }

    // a '%' without two hex digits after it stays as it is ("%zz", "50%"), as in the URL standard
    std::string url::decode(const std::string& str)
    {
        auto hex = [](char h) { return h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1; };
        std::string decoded;
        size_t      i = 0;

        while(i < str.size())
        {
            char c = str[i];
            if(c == '%' && i + 2 < str.size() && hex(str[i + 1]) >= 0 && hex(str[i + 2]) >= 0)
            {
                c  = static_cast<char>(hex(str[i + 1]) * 16 + hex(str[i + 2]));
                i += 2;
            } else if(c == '+')
            {
                c = ' ';
            }
            decoded += c;
            i++;
        }

        return decoded;
    }

    url resolve(const url& b, const url& r)
    {
        // RFC 3986 §5.2.2, keeping dot segments
        if(r.has_scheme())
        {
            return r;
        }
        if(r.has_authority())
        {
            return {b.scheme(), r.authority(), r.path(), r.query(), r.fragment()};
        }
        if(r.has_path())
        {
            if(is_url_path_absolute(r.path()))
            {
                return {b.scheme(), b.authority(), r.path(), r.query(), r.fragment()};
            }
            std::string path = url_path_resolve(b.path(), r.path());
            return {b.scheme(), b.authority(), path, r.query(), r.fragment()};
        }
        if(r.has_query())
        {
            return {b.scheme(), b.authority(), b.path(), r.query(), r.fragment()};
        }
        return {b.scheme(), b.authority(), b.path(), b.query(), r.fragment()};
    }

} // namespace yurba::html
