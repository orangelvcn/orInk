#define NOMINMAX
#include "ai_client.h"
#include <windows.h>
#include <wincrypt.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Web.Http.h>
#include <winrt/Windows.Web.Http.Filters.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <algorithm>
#include <thread>
#include <list>

namespace ink::ai {
using namespace winrt::Windows::Data::Json;
using namespace winrt::Windows::Web::Http;
using namespace winrt::Windows::Storage::Streams;
using namespace winrt::Windows::Foundation;
using S=std::wstring;
using J=JsonObject;
using A=JsonArray;
static auto Str(const S& s){return JsonValue::CreateStringValue(s);}
static J Obj(std::initializer_list<std::pair<const wchar_t*,IJsonValue>> pairs){
    J o;for(auto& [k,v]:pairs)o.SetNamedValue(k,v);return o;
}
static A Arr(const IJsonValue& v){A a;a.Append(v);return a;}
static S Get(const J& o,LPCWSTR k){
    if(!o || !o.HasKey(k))return {};
    auto v=o.GetNamedValue(k);
    return v.ValueType()==JsonValueType::String?S(v.GetString()):S{};
}
S Encode(const std::vector<unsigned char>& png) {
    DWORD n=0,flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    if(png.empty() || png.size()>5*1024*1024 ||
       !CryptBinaryToStringW(png.data(),DWORD(png.size()),flags,nullptr,&n))return {};
    S s(n,0);
    if(!CryptBinaryToStringW(png.data(),DWORD(png.size()),flags,s.data(),&n))return {};
    s.resize(n);return s;
}

S Endpoint(const Settings& s) {
    S root=s.base;
    while(!root.empty() && root.back()==L'/')root.pop_back();
    if(s.api==L"gemini")return root+L"/models/"+s.model+(s.stream?L":streamGenerateContent?alt=sse":L":generateContent");
    S tail=s.api==L"chat"?L"/chat/completions":s.api==L"responses"?L"/responses":L"/messages";
    return root.ends_with(tail)?root:root+tail;
}
S Validate(const Settings& s) {
    if(s.api!=L"chat" && s.api!=L"responses" && s.api!=L"gemini" && s.api!=L"claude")return L"请选择接口协议";
    if(s.effort!=L"auto" && s.effort!=L"none" && s.effort!=L"low" && s.effort!=L"high" && s.effort!=L"max")return L"请选择思考强度";
    if(s.model.empty() || s.model.size()>256 || s.model.find_first_of(L"\r\n\t ")!=S::npos)return L"请填写支持图片的模型 ID";
    if(s.api==L"gemini" && s.model.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")!=S::npos)
        return L"Gemini 请填模型 ID，不带 models/ 前缀";
    if(s.key.size()>4096 || std::any_of(s.key.begin(),s.key.end(),[](wchar_t c){return c<33 || c>126;}))return L"密钥含空格或无效字符";
    if(s.prompt.size()>4096 || s.limit.size()>512 || s.mode.size()>32)return L"提示词或解法要求过长";
    if(s.base.empty() || s.base.size()>2048 || s.base.find_first_of(L"\\?#@ \t\r\n")!=S::npos || s.base.find(L'\0')!=S::npos)
        return L"请使用不含用户信息、查询参数和片段的 API 地址";
    try {
        Uri uri(Endpoint(s));
        if(uri.Host().empty() || !uri.UserName().empty() || !uri.Password().empty())return L"接口地址无效";
        bool local=uri.Host()==L"localhost" || uri.Host()==L"127.0.0.1" || uri.Host()==L"[::1]";
        if(uri.SchemeName()!=L"https" && !(local && uri.SchemeName()==L"http"))return L"远程接口必须使用 HTTPS";
        if(!local && s.key.empty())return L"请输入该地址对应的 API 密钥";
    } catch(...) {return L"接口地址无效";}
    return {};
}

#ifdef AI_TEST
// Tests use a throwaway registry key, separate even for parallel builds.
static const S configPath=L"Software\\InkStudioTest-"+std::to_wstring(GetCurrentProcessId());
#else
static const S configPath=L"Software\\InkStudio";
#endif
static J Serialize(const Settings& s) {
    return Obj({{L"api",Str(s.api)},{L"base",Str(s.base)},{L"key",Str(s.key)},{L"model",Str(s.model)},
        {L"effort",Str(s.effort)},{L"mode",Str(s.mode)},{L"prompt",Str(s.prompt)},{L"limit",Str(s.limit)},
        {L"stream",JsonValue::CreateBooleanValue(s.stream)}});
}
static bool Store(const J& record){
    auto json=record.Stringify();
    DATA_BLOB in{DWORD(2*json.size()),reinterpret_cast<BYTE*>(const_cast<wchar_t*>(json.c_str()))},out{};
    if(!CryptProtectData(&in,L"InkStudio AI",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return false;
    auto e=RegSetKeyValueW(HKEY_CURRENT_USER,configPath.c_str(),L"AI",REG_BINARY,out.pbData,out.cbData);
    LocalFree(out.pbData);return e==ERROR_SUCCESS;
}
bool Forget() {
    auto e=RegDeleteKeyValueW(HKEY_CURRENT_USER,configPath.c_str(),L"AI");
#ifdef AI_TEST
    RegDeleteKeyW(HKEY_CURRENT_USER,configPath.c_str());
#endif
    return e==ERROR_SUCCESS || e==ERROR_FILE_NOT_FOUND;
}
bool WriteProfiles(const Profiles& p){
    if(p.active<-1 || p.active>=int(p.slots.size()) || (p.active>=0 && !p.slots[p.active]))return false;
    J record;
    record.SetNamedValue(L"active",JsonValue::CreateNumberValue(p.active));
    bool any=false;
    for(size_t i=0;i<p.slots.size();++i)if(p.slots[i]){
        if(!Validate(*p.slots[i]).empty())return false;
        record.SetNamedValue(std::to_wstring(i),Serialize(*p.slots[i]));any=true;
    }
    return any?Store(record):Forget();
}
bool ReadProfiles(Profiles& p) {
    std::vector<BYTE> bytes(1024*1024);DWORD n=DWORD(bytes.size());
    if(RegGetValueW(HKEY_CURRENT_USER,configPath.c_str(),L"AI",RRF_RT_REG_BINARY,nullptr,bytes.data(),&n)!=ERROR_SUCCESS)return false;
    DATA_BLOB in{n,bytes.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return false;
    S raw(reinterpret_cast<const wchar_t*>(out.pbData),out.cbData/2);
    SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
    try {
        auto record=J::Parse(raw);
        Profiles saved;
        const bool legacy=!record.HasKey(L"active");
        saved.active=legacy?0:int(record.GetNamedNumber(L"active"));
        if(saved.active<-1 || saved.active>=int(saved.slots.size()))return false;
        for(size_t i=0;i<saved.slots.size();++i){
            auto name=std::to_wstring(i);
            if(legacy?i!=0:!record.HasKey(name))continue;
            auto o=legacy?record:record.GetNamedObject(name);
            Settings x;
            x.api=Get(o,L"api");x.base=Get(o,L"base");x.key=Get(o,L"key");x.model=Get(o,L"model");
            x.prompt=Get(o,L"prompt");x.limit=Get(o,L"limit");x.mode=Get(o,L"mode");x.stream=o.GetNamedBoolean(L"stream");
            if(o.HasKey(L"effort"))x.effort=Get(o,L"effort");
            if(!Validate(x).empty())return false;
            saved.slots[i]=std::move(x);
        }
        if(saved.active>=0 && !saved.slots[saved.active])return false;
        p=std::move(saved);return true;
    }catch(...){return false;}
}
#ifdef AI_TEST
// Store the previous single-profile format to exercise migration.
bool Save(const Settings& s) {return Validate(s).empty() && Store(Serialize(s));}
bool Load(Settings& s) {
    Profiles p;if(!ReadProfiles(p)||p.active<0)return false;
    s=*p.slots[p.active];return true;
}
#endif

static J Body(const Settings& s,const S& png,const History& history,const S& question) {
    bool gem=s.api==L"gemini",claude=s.api==L"claude",resp=s.api==L"responses";
    J body;A messages;
    S instructions=s.prompt+L"\n解题模式："+s.mode;
    if(s.mode==L"启发提示")instructions+=L"。只提供逐层提示和引导问题，暂不公布答案。";
    if(s.mode==L"批改过程")instructions+=L"。找出手写推导的第一处错误，说明原因及正确写法。";
    if(s.mode==L"举一反三")instructions+=L"。先解原题，再出一道同类变式并附解答。";
    instructions+=LR"plot(
涉及二重积分区域、函数图像或用户要求作图时，若可用平面函数表示，在讲解后附一个 inkplot 代码块供本地绘制。仅限下面的 JSON 格式，按题修改数值，不要生成可执行代码。示例：
```inkplot
{"title":"积分区域 D","x":[-0.2,1.25],"y":[-0.2,1.25],"regions":[{"var":"x","range":[0,1],"low":"x^2","high":"sqrt(x)"}],"curves":[{"var":"x","range":[0,1.1],"expr":"x^2"}],"points":[[1,1,"A"]]}
```
x、y 是坐标显示区间，range 和坐标用数值或 "2*pi" 等常量表达式。var 可以是 x 或 y，low/high 给出另一坐标上下界，分块可用多个区域。可省略不用的字段。可选字段示例：
"parametric":[{"range":[0,"2*pi"],"x":"2*cos(t)","y":"sin(t)","label":"椭圆"}] 表示参数方程，
"polar":[{"range":[0,"2*pi"],"r":"1+cos(theta)","fill":true}] 表示极坐标曲线和阴影，inner 可给内径，
"segments":[{"points":[[0,0],[1,1],[1,0]],"closed":true},{"from":[0,0],"to":[1,2],"dashed":true,"arrow":true}] 表示线段、几何图形和向量。只画题目需要的图，范围留边。表达式支持 pi e + - * / ^ sin cos tan cot sec csc sqrt cbrt abs exp ln lg log10 asin acos atan arcsin arccos arctan，优先显式乘号。)plot";
    if(s.mode.empty())instructions=s.prompt;
    if(!s.limit.empty())instructions+=L"\n解法要求："+s.limit;
    if(gem)body.SetNamedValue(L"systemInstruction",Obj({{L"parts",Arr(Obj({{L"text",Str(instructions)}}))}}));
    else {
        body.SetNamedValue(L"model",Str(s.model));
        body.SetNamedValue(L"stream",JsonValue::CreateBooleanValue(s.stream));
        if(s.api==L"chat" && s.effort!=L"auto" && Uri(s.base).Host()==L"api.deepseek.com"){
            bool off=s.effort==L"none";
            body.SetNamedValue(L"thinking",Obj({{L"type",Str(off?L"disabled":L"enabled")}}));
            if(!off)body.SetNamedValue(L"reasoning_effort",Str(s.effort));
        }
        if(claude){
            body.SetNamedValue(L"system",Str(instructions));
            body.SetNamedValue(L"max_tokens",JsonValue::CreateNumberValue(8192));
        }else if(resp){
            body.SetNamedValue(L"instructions",Str(instructions));
            body.SetNamedValue(L"store",JsonValue::CreateBooleanValue(false));
        }else messages.Append(Obj({{L"role",Str(L"system")},{L"content",Str(instructions)}}));
    }
    bool first=true;
    auto add=[&](bool user,const S& text){
        A parts;
        if(first && !png.empty()){
            if(gem)parts.Append(Obj({{L"inlineData",Obj({{L"mimeType",Str(L"image/png")},{L"data",Str(png)}})}}));
            else if(claude)parts.Append(Obj({{L"type",Str(L"image")},{L"source",Obj({{L"type",Str(L"base64")},{L"media_type",Str(L"image/png")},{L"data",Str(png)}})}}));
            else {
                auto url=Str(L"data:image/png;base64,"+png);
                parts.Append(resp?Obj({{L"type",Str(L"input_image")},{L"image_url",url}}):
                    Obj({{L"type",Str(L"image_url")},{L"image_url",Obj({{L"url",url}})}}));
            }
        }
        auto part=Obj({{L"text",Str(text)}});
        if(!gem)part.SetNamedValue(L"type",Str(resp?L"input_text":L"text"));
        parts.Append(part);
        auto turn=Obj({{L"role",Str(user?L"user":gem?L"model":L"assistant")}});
        if((!first || png.empty()) && !gem)turn.SetNamedValue(L"content",Str(text));
        else turn.SetNamedValue(gem?L"parts":L"content",parts);
        messages.Append(turn);first=false;
    };
    for(auto& t:history){add(true,t.question);add(false,t.answer);}
    add(true,question);
    body.SetNamedValue(gem?L"contents":resp?L"input":L"messages",messages);
    return body;
}

namespace {
// Classify known API failures. Never echo a third-party message, which may
// contain credentials, the user's prompt, or a data URL with the whole question.
S ErrorHint(const J& data){
    if(!data)return {};
    S s=Get(data,L"code")+L" "+Get(data,L"type")+L" "+Get(data,L"message")+L" "+Get(data,L"param");
    for(auto& c:s)if(c>=L'A' && c<=L'Z')c+=32;
    auto any=[&](std::initializer_list<LPCWSTR> terms){
        for(auto word:terms)if(s.find(word)!=S::npos)return true;
        return false;
    };
    if(any({L"invalid_api_key",L"authentication",L"api key",L"api_key_invalid",L"密钥"}))return L"密钥无效，请核对当前配置和服务商";
    if(any({L"quota",L"insufficient",L"balance",L"billing",L"余额",L"额度"}))return L"可用额度不足，请检查余额或计费限制";
    if(any({L"rate_limit",L"rate limit",L"too many requests",L"限流"}))return L"请求频率超过限制，请稍后重试";
    if(any({L"context_length",L"too many tokens",L"maximum context",L"上下文"}))return L"超过上下文长度，请清空对话或缩小框题范围";
    if(any({L"model_not_found",L"model not found",L"does not exist",L"模型不存在"}))return L"模型不存在或无权访问，请核对模型 ID";
    if(any({L"reasoning_effort",L"thinking"}))return L"模型不接受当前思考参数，请改用自动强度";
    if(any({L"image",L"vision",L"multimodal",L"图片",L"图像"}))return L"图片请求被拒，请核对模型的识图能力和图片限制";
    return {};
}
struct Stream {
    Job& job;
    std::string pending;
    bool complete=false,events=false;
    size_t total=0;
    void Append(const S& s) {
        if(s.empty())return;
        std::lock_guard guard(job.lock);
        if(job.result.text.size()+s.size()>65536)throw L"回答超过长度限制，已停止接收";
        job.result.text+=s;
    }
    static bool Has(const J& o,LPCWSTR key,JsonValueType type){
        return o && o.HasKey(key) && o.GetNamedValue(key).ValueType()==type;
    }
    static J Child(const J& o,LPCWSTR key){
        return Has(o,key,JsonValueType::Object)?o.GetNamedObject(key):J{nullptr};
    }
    static J First(const J& o,LPCWSTR key){
        if(!Has(o,key,JsonValueType::Array))return nullptr;
        auto a=o.GetNamedArray(key);
        if(!a.Size() || a.GetAt(0).ValueType()!=JsonValueType::Object)return nullptr;
        return a.GetObjectAt(0);
    }
    void Parts(const J& o,LPCWSTR key){
        if(!Has(o,key,JsonValueType::Array))return;
        for(auto v:o.GetNamedArray(key)){
            if(v.ValueType()!=JsonValueType::Object)continue;
            auto p=v.GetObject();
            if(Has(p,L"thought",JsonValueType::Boolean) && p.GetNamedBoolean(L"thought"))continue;
            if(Get(p,L"type")!=L"thinking" && Get(p,L"type")!=L"reasoning")Append(Get(p,L"text"));
        }
    }
    void Parse(const std::string& data) {
        if(data=="[DONE]"){complete=true;return;}
        J o{nullptr};
        if(!J::TryParse(winrt::to_hstring(data),o))throw L"接口返回了无法识别的数据，请核对协议和流式输出设置";
        auto type=Get(o,L"type");
        if((o.HasKey(L"error") && o.GetNamedValue(L"error").ValueType()!=JsonValueType::Null) || type==L"error" || type==L"response.failed")
        {
            auto err=Child(o,L"error");
            if(!err)err=Child(Child(o,L"response"),L"error");
            auto reason=ErrorHint(err?err:o);
            if(!reason.empty())throw reason;
            throw L"服务端返回错误，请检查模型、额度和图片支持情况";
        }
        if(type==L"response.incomplete")throw L"回答未完成，请缩短题目或调整模型限制";
        if(type==L"response.completed" || type==L"message_stop"){complete=true;return;}
        if(type==L"message_delta" && Get(Child(o,L"delta"),L"stop_reason")==L"max_tokens")
            throw L"回答达到模型长度限制";
        if(type==L"response.output_text.delta" || type==L"response.refusal.delta")Append(Get(o,L"delta"));
        else if(type==L"content_block_delta")Append(Get(Child(o,L"delta"),L"text"));
        else if(auto choice=First(o,L"choices")){
            auto msg=Child(choice,L"message");
            if(!msg)msg=Child(choice,L"delta");
            if(Has(msg,L"content",JsonValueType::Array))Parts(msg,L"content");
            else Append(Get(msg,L"content"));
            auto reason=Get(choice,L"finish_reason");
            if(reason==L"length")throw L"回答达到模型长度限制";
            if(reason==L"content_filter")throw L"服务商已过滤部分回答";
        }else if(auto candidate=First(o,L"candidates")){
            Parts(Child(candidate,L"content"),L"parts");
            auto reason=Get(candidate,L"finishReason");
            if(reason==L"MAX_TOKENS")throw L"Gemini 回答达到长度限制，请缩短题目或分步提问";
            if(reason==L"SAFETY")throw L"Gemini 因安全策略中止了回答";
            if(!reason.empty() && reason!=L"STOP" && reason!=L"FINISH_REASON_UNSPECIFIED")
                throw L"Gemini 回答未完成，请检查题目及模型设置";
        }else if(!Get(Child(o,L"promptFeedback"),L"blockReason").empty())throw L"Gemini 未接受本次请求";
        else if(Has(o,L"output",JsonValueType::Array)){
            for(auto v:o.GetNamedArray(L"output"))if(v.ValueType()==JsonValueType::Object){
                auto part=v.GetObject();
                if(Get(part,L"type")!=L"reasoning")Parts(part,L"content");
            }
        }else if(Has(o,L"content",JsonValueType::Array))Parts(o,L"content");
        else Append(Get(o,L"output_text"));
        if(Get(o,L"stop_reason")==L"max_tokens" || Get(o,L"status")==L"incomplete")throw L"回答未完成，请缩短题目";
    }
    // Decode only whole UTF-8 lines. Network reads can split a codepoint anywhere.
    void Feed(std::string_view bytes,bool eof=false){
        total+=bytes.size();
        if(total>8*1024*1024)throw L"接口返回内容过大";
        pending+=bytes;
        if(pending.starts_with("\xef\xbb\xbf"))pending.erase(0,3);
        auto p=pending.find_first_not_of(" \r\n\t");
        if(!events && p!=std::string::npos && pending[p]=='{'){
            if(eof)Parse(pending);
            return;
        }
        if(eof)pending+='\n';
        size_t i=0;
        while(!complete){
            auto end=pending.find('\n',i);if(end==std::string::npos)break;
            std::string line=pending.substr(i,end-i);i=end+1;
            if(!line.starts_with("data:"))continue;
            events=true;
            auto b=line.find_first_not_of(" \t\r",5);
            if(b!=std::string::npos)Parse(line.substr(b,line.find_last_not_of(" \t\r")-b+1));
        }
        pending.erase(0,i);
    }
};

template<class T> auto Wait(const T& op,Job& job,ULONGLONG deadline) {
    using Async=winrt::Windows::Foundation::AsyncStatus;
    while(op.Status()==Async::Started) {
        if(job.stop || GetTickCount64()>deadline){
            op.Cancel();throw L"等待超时或已停止，请重试";
        }
        Sleep(8);
    }
    return op.get();
}
void Run(Job& job,const Settings& s,const S& png,const History& history,const S& question){
    if(auto error=Validate(s);!error.empty())throw error;
    Filters::HttpBaseProtocolFilter filter;
    filter.AllowAutoRedirect(false);filter.AllowUI(false);filter.CookieUsageBehavior(Filters::HttpCookieUsageBehavior::NoCookies);
    filter.CacheControl().WriteBehavior(Filters::HttpCacheWriteBehavior::NoCache);
    HttpClient client(filter);
    HttpRequestMessage msg(HttpMethod::Post(),Uri(Endpoint(s)));
    if(!s.key.empty()){
        auto headers=msg.Headers();
        if(s.api==L"claude")headers.Append(L"x-api-key",s.key);
        else if(s.api==L"gemini")headers.Append(L"x-goog-api-key",s.key);
        else headers.Append(L"Authorization",L"Bearer "+s.key);
    }
    if(s.api==L"claude")msg.Headers().Append(L"anthropic-version",L"2023-06-01");
    msg.Content(HttpStringContent(Body(s,png,history,question).Stringify(),UnicodeEncoding::Utf8,L"application/json"));
    if(job.stop)return;
    auto deadline=GetTickCount64()+180000;
    auto response=Wait(client.SendRequestAsync(msg,HttpCompletionOption::ResponseHeadersRead),job,deadline);
    if(!response.IsSuccessStatusCode()){
        auto status=int(response.StatusCode());
        S reason=status==401 || status==403?L"请检查 API 密钥和访问权限":status==429?L"请求过多或额度不足":
            status==404?L"请检查协议、接口地址和模型 ID":status>=300 && status<400?L"已拒绝重定向，请直接填写目标地址":
            L"请检查模型是否支持图片及当前请求格式";
        if(status>=400)try{
            auto end=std::min(deadline,GetTickCount64()+1500);
            auto input=Wait(response.Content().ReadAsInputStreamAsync(),job,end);
            Buffer buf(8192);
            auto data=Wait(input.ReadAsync(buf,buf.Capacity(),InputStreamOptions::None),job,end);
            J o{nullptr};
            if(J::TryParse(winrt::to_hstring(std::string_view(reinterpret_cast<const char*>(data.data()),data.Length())),o)){
                auto err=Stream::Child(o,L"error");
                if(auto hint=ErrorHint(err?err:o);!hint.empty())reason=std::move(hint);
            }
        }catch(...){/* Keep the HTTP status when there is no readable JSON body. */}
        throw L"HTTP "+std::to_wstring(status)+L" · "+reason;
    }
    auto input=Wait(response.Content().ReadAsInputStreamAsync(),job,deadline);
    Stream stream{job,{}};
    Buffer buffer(32768);
    try {
        while(!job.stop && !stream.complete){
            auto data=Wait(input.ReadAsync(buffer,buffer.Capacity(),InputStreamOptions::Partial),job,deadline);
            stream.Feed({reinterpret_cast<const char*>(data.data()),data.Length()},!data.Length());
            if(!data.Length())break;
        }
    }catch(const winrt::hresult_error&){throw L"读取回答失败，请检查网络、协议或关闭流式输出再试";}
    if(job.Read().text.empty())throw L"没有收到可显示的回答，请核对模型和协议";
}
}
std::shared_ptr<Job> Ask(Settings settings,S image,History history,S question){
    auto job=std::make_shared<Job>();
    // Keep handles separate from Job so the last reference can safely die on
    // the worker. Only reap signalled threads here. Drain others at app exit.
    struct Workers{
        std::mutex lock;
        std::list<std::jthread> threads;
        ~Workers(){for(auto& t:threads)t.request_stop();}
    };
    static Workers workers;
    std::lock_guard serialize(workers.lock);
    workers.threads.remove_if([](std::jthread& t){return WaitForSingleObject(t.native_handle(),0)==WAIT_OBJECT_0;});
    if(workers.threads.size()>=4){
        job->result={L"",L"正在结束前面的请求，请稍后重试",true};return job;
    }
    workers.threads.emplace_back([job,s=std::move(settings),img=std::move(image),h=std::move(history),q=std::move(question)](std::stop_token token){
        std::stop_callback cancel(token,[&]{job->stop=true;});
        S error;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Leave {~Leave(){winrt::uninit_apartment();}} leave;
            Run(*job,s,img,h,q);
        }catch(const S& why){error=why;}
        catch(const wchar_t* why){error=why;}
        catch(...){error=L"连接失败，请检查网络、证书与接口地址";}
#ifdef AI_TEST
        if(auto delay=testCancelDelayMs.load();job->stop && delay){
            ++testInCleanup;Sleep(delay);--testInCleanup;
        }
#endif
        std::lock_guard guard(job->lock);
        job->result.error=std::move(error);job->result.done=true;
    });
    return job;
}
} // namespace ink::ai
