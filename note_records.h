#pragma once
#include <map>
#include <set>
#include <sstream>
#include <algorithm>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")

struct NoteRecord {
    wstring sourceId,sourceName,modifiedBy,modifiedByName,modifiedAt,kind,conflictOf;
    double order=0;
    bool deleted=false;
    map<wstring,double> clock;
    string rtf;
};
struct NoteBlock { LONG start=0,end=0; wstring text,kind; string rtf; };
struct VisibleNote { wstring id; NoteBlock block; winrt::com_ptr<ITextRange> anchor; };
map<wstring,NoteRecord> noteRecords;
map<wstring,map<wstring,double>> removedNotes;
vector<VisibleNote> visibleNotes;
wstring deviceId,deviceName;
string loadedView;
struct NoteSaveTransaction {
    map<wstring,NoteRecord> records=noteRecords;
    map<wstring,map<wstring,double>> removed=removedNotes;
    vector<VisibleNote> visible=visibleNotes;
    bool committed=false;
    ~NoteSaveTransaction(){if(!committed){noteRecords=move(records);removedNotes=move(removed);visibleNotes=move(visible);}}
};
VisibleNote trackNote(const wstring& id,const NoteBlock& block){
    VisibleNote result{id,block,{}};auto document=textDocument();
    winrt::check_hresult(document->Range(block.start,block.end,result.anchor.put()));return result;
}

wstring newId(){GUID id;winrt::check_hresult(CoCreateGuid(&id));wchar_t value[40];StringFromGUID2(id,value,40);return wstring(value+1,36);}
wstring hashId(string_view data){
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;DWORD size=0,done=0;
    auto check=[](NTSTATUS status){if(status<0)throw runtime_error("SHA256");};
    check(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0));
    try{
        check(BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,(PUCHAR)&size,sizeof(size),&done,0));
        vector<unsigned char> object(size);unsigned char digest[32];
        check(BCryptCreateHash(alg,&hash,object.data(),size,nullptr,0,0));
        check(BCryptHashData(hash,(PUCHAR)data.data(),(ULONG)data.size(),0));
        check(BCryptFinishHash(hash,digest,sizeof(digest),0));
        ostringstream out;writeHex(out,string_view((char*)digest,sizeof(digest)));
        BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);return wstring(winrt::to_hstring(out.str()));
    }catch(...){if(hash)BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);throw;}
}
wstring utcNow(){
    SYSTEMTIME now;GetSystemTime(&now);wchar_t value[32];
    swprintf_s(value,L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds);
    return value;
}
void initializeDevice(){
    wchar_t name[MAX_COMPUTERNAME_LENGTH+1];DWORD length=MAX_COMPUTERNAME_LENGTH+1;
    if(!GetComputerName(name,&length))throw runtime_error("device name");deviceName.assign(name,length);
    auto path=base/L".device-id";
    if(fs::exists(path)){
        ifstream in(path);string id;in>>id;
        if(id.size()!=36 || id.find_first_not_of("0123456789abcdefABCDEF-")!=string::npos)throw runtime_error("device id");
        deviceId=winrt::to_hstring(id);return;
    }
    deviceId=newId();auto temp=path;temp+=L".tmp";ofstream out(temp);out<<winrt::to_string(deviceId);out.close();
    if(!out || !MoveFileEx(temp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH))throw runtime_error("save device id");
}
string readRtf(HWND control,bool selection=false){
    string rtf;EDITSTREAM stream{(DWORD_PTR)&rtf,0,streamOut};
    SendMessage(control,EM_STREAMOUT,SF_RTF|(selection?SFF_SELECTION:0),(LPARAM)&stream);
    if(stream.dwError || rtf.empty())throw runtime_error("read RTF");return rtf;
}
void putRtf(HWND control,const string& rtf,bool append=false){
    Reader reader{rtf};EDITSTREAM stream{(DWORD_PTR)&reader,0,streamIn};
    SendMessage(control,EM_STREAMIN,SF_RTF|(append?SFF_SELECTION:0),(LPARAM)&stream);
    if(stream.dwError)throw runtime_error("invalid RTF");
}
wstring controlText(HWND control){
    GETTEXTLENGTHEX length{GTL_NUMCHARS|GTL_PRECISE,1200};
    auto size=(size_t)SendMessage(control,EM_GETTEXTLENGTHEX,(WPARAM)&length,0);
    wstring text(size+2,L'\0');GETTEXTEX get{(DWORD)(text.size()*sizeof(wchar_t)),GT_DEFAULT,1200,nullptr,nullptr};
    text.resize((size_t)SendMessage(control,EM_GETTEXTEX,(WPARAM)&get,(LPARAM)text.data()));return text;
}
struct HiddenEditor {
    HWND window=CreateWindow(MSFTEDIT_CLASS,L"",WS_POPUP|ES_MULTILINE,0,0,400,200,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
    HiddenEditor(){if(!window)throw runtime_error("RTF editor");}
    ~HiddenEditor(){DestroyWindow(window);}
};

// Physical wraps are not paragraphs. Only actual paragraph marks split records.
vector<NoteBlock> splitNotes(HWND control){
    CHARRANGE selected;SendMessage(control,EM_EXGETSEL,0,(LPARAM)&selected);
    POINT scroll;SendMessage(control,EM_GETSCROLLPOS,0,(LPARAM)&scroll);
    auto text=controlText(control);vector<NoteBlock> blocks;HiddenEditor scratch;
    try{
        LONG start=0;bool previousOrdered=false;
        while(start<=(LONG)text.size()){
            auto delimiter=text.find(L'\r',start);LONG end=delimiter==wstring::npos?(LONG)text.size():(LONG)delimiter;
            // The implicit final empty paragraph of an empty document is not a note.
            if(text.empty())break;
            SendMessage(control,EM_SETSEL,start,start);PARAFORMAT2 para{sizeof(para)};
            SendMessage(control,EM_GETPARAFORMAT,0,(LPARAM)&para);
            bool ordered=para.wNumbering>=PFN_ARABIC;
            wstring kind=ordered?L"ordered-list":para.wNumbering==PFN_BULLET?L"unordered-list-item":L"paragraph";
            bool restart=(para.wNumberingStyle&PFNS_NEWNUMBER)!=0;
            if(ordered && previousOrdered && !restart){blocks.back().end=end;blocks.back().text+=L"\r"+text.substr(start,end-start);}
            else blocks.push_back({start,end,text.substr(start,end-start),kind,{}});
            previousOrdered=ordered;
            if(delimiter==wstring::npos)break;start=end+1;
        }
        for(auto& block:blocks){
            // Include the paragraph mark to preserve list and paragraph properties.
            // RichEdit's final paragraph mark lives at text.length(), and must
            // be selected too or the last list item's numbering is omitted.
            LONG selectionEnd=block.end+1;
            SendMessage(control,EM_SETSEL,block.start,selectionEnd);
            CHARRANGE actualSelection;SendMessage(control,EM_EXGETSEL,0,(LPARAM)&actualSelection);
            if(actualSelection.cpMax==actualSelection.cpMin){
                CHARFORMAT2 font{sizeof(font)};PARAFORMAT2 paragraph{sizeof(paragraph)};
                SendMessage(control,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&font);SendMessage(control,EM_GETPARAFORMAT,0,(LPARAM)&paragraph);
                SetWindowText(scratch.window,L"");SendMessage(scratch.window,EM_SETCHARFORMAT,SCF_ALL,(LPARAM)&font);SendMessage(scratch.window,EM_SETPARAFORMAT,0,(LPARAM)&paragraph);
            }else putRtf(scratch.window,readRtf(control,true));
            auto actual=controlText(scratch.window);
            if(actual.size()>block.text.size()){
                SendMessage(scratch.window,EM_SETSEL,block.text.size(),-1);
                SendMessage(scratch.window,EM_REPLACESEL,FALSE,(LPARAM)L"");
            }
            block.rtf=readRtf(scratch.window);
        }
    }catch(...){SendMessage(control,EM_EXSETSEL,0,(LPARAM)&selected);throw;}
    SendMessage(control,EM_EXSETSEL,0,(LPARAM)&selected);SendMessage(control,EM_SETSCROLLPOS,0,(LPARAM)&scroll);
    return blocks;
}
void touchNote(NoteRecord& note){
    if(deviceId.empty())throw runtime_error("missing device identity");
    auto& revision=note.clock[deviceId];if(revision>=9007199254740990.)throw runtime_error("revision limit");
    ++revision;note.modifiedAt=utcNow();note.modifiedBy=deviceId;note.modifiedByName=deviceName;
}

// Align paragraphs against the displayed baseline, so edits on any source retain
// the original note ID. Insertions and removals do not renumber neighboring notes.
vector<int> alignNotes(const vector<NoteBlock>& blocks){
    size_t n=visibleNotes.size(),m=blocks.size();
    if(n && m>16000000/n)throw runtime_error("too many note changes in one save");
    vector<int> dp((n+1)*(m+1));auto at=[&](size_t i,size_t j)->int&{return dp[i*(m+1)+j];};
    vector<pair<LONG,LONG>> positions(n);
    for(size_t i=0;i<n;++i)if(visibleNotes[i].anchor){
        visibleNotes[i].anchor->GetStart(&positions[i].first);visibleNotes[i].anchor->GetEnd(&positions[i].second);
    }
    for(size_t i=0;i<=n;++i)at(i,0)=(int)i*4;
    for(size_t j=0;j<=m;++j)at(0,j)=(int)j*4;
    auto cost=[&](size_t i,size_t j){
        if(visibleNotes[i].block.text!=blocks[j].text)return 4;
        auto [start,end]=positions[i];
        return (start<blocks[j].end && end>blocks[j].start) || (start==end && start==blocks[j].start)?0:1;
    };
    for(size_t i=1;i<=n;++i)for(size_t j=1;j<=m;++j)
        at(i,j)=(std::min)({at(i-1,j)+4,at(i,j-1)+4,at(i-1,j-1)+cost(i-1,j-1)});
    vector<int> matches(m,-1);size_t i=n,j=m;
    while(i||j){
        if(i&&j && at(i,j)==at(i-1,j-1)+cost(i-1,j-1)){matches[--j]=(int)--i;}
        else if(j&&at(i,j)==at(i,j-1)+4)--j;else --i;
    }
    // Cut/paste can move whole notes. Prefer an exact surviving record even
    // across sequence boundaries instead of treating a move as two replacements.
    vector<int> exact(m,-1);set<int> reserved;
    for(size_t j=0;j<m;++j){
        int best=-1,bestScore=-1;
        for(size_t i=0;i<n;++i)if(!reserved.count((int)i) && visibleNotes[i].block.text==blocks[j].text){
            auto [start,end]=positions[i];int score=(start<blocks[j].end && end>blocks[j].start)?4:0;
            if(matches[j]==(int)i)score+=2;
            if(score>bestScore){bestScore=score;best=(int)i;}
        }
        if(best>=0){exact[j]=best;reserved.insert(best);}
    }
    for(size_t j=0;j<m;++j){
        if(exact[j]>=0)matches[j]=exact[j];
        else if(matches[j]>=0 && !reserved.count(matches[j]))reserved.insert(matches[j]);
        else matches[j]=-1;
    }
    return matches;
}
void updateNoteRecords(){
    auto blocks=splitNotes(edit);auto matches=alignNotes(blocks);
    auto records=noteRecords;vector<VisibleNote> next;set<wstring> retained;
    double previousOrder=0;wstring previousId;
    for(size_t i=0;i<blocks.size();++i){
        wstring id=matches[i]<0?newId():visibleNotes[matches[i]].id;
        bool created=matches[i]<0;auto& note=records[id];
        bool changed=created || note.deleted || blocks[i].kind!=note.kind ||
            blocks[i].rtf!=visibleNotes[matches[i]].block.rtf;
        if(created){note.sourceId=deviceId;note.sourceName=deviceName;}
        if(created || note.order<previousOrder || (note.order==previousOrder && id<previousId)){
            double following=previousOrder+2048;
            for(size_t j=i+1;j<blocks.size();++j)if(matches[j]>=0){
                double candidate=records[visibleNotes[matches[j]].id].order;
                if(candidate>previousOrder){following=candidate;break;}
            }
            note.order=previousOrder+(following-previousOrder)/2;
            if(!(note.order>previousOrder && note.order<following))throw runtime_error("note order precision exhausted");
            changed=true;
        }
        previousOrder=note.order;previousId=id;
        if(changed){note.kind=blocks[i].kind;note.rtf=blocks[i].rtf;note.deleted=false;touchNote(note);}
        retained.insert(id);next.push_back(trackNote(id,blocks[i]));
    }
    for(auto& old:visibleNotes)if(!retained.count(old.id)){
        auto& note=records[old.id];touchNote(note);removedNotes[old.id]=note.clock;records.erase(old.id);
    }
    noteRecords=move(records);visibleNotes=move(next);
}
void displayNotes(){
    vector<wstring> ids;for(auto& [id,note]:noteRecords)if(!note.deleted)ids.push_back(id);
    sort(ids.begin(),ids.end(),[](auto& a,auto& b){return noteRecords[a].order==noteRecords[b].order?a<b:noteRecords[a].order<noteRecords[b].order;});
    SetWindowText(edit,L"");HiddenEditor scratch;vector<LONG> starts;
    for(size_t i=0;i<ids.size();++i){
        auto& note=noteRecords[ids[i]];putRtf(scratch.window,note.rtf);auto text=controlText(scratch.window);
        // Canonical records contain no artificial trailing paragraph separator.
        LONG start=(LONG)controlText(edit).size();starts.push_back(start);SendMessage(edit,EM_SETSEL,-1,-1);
        putRtf(edit,note.rtf,true);
        SendMessage(edit,EM_SETSEL,start+(LONG)text.size(),-1);SendMessage(edit,EM_REPLACESEL,FALSE,(LPARAM)L"");
        if(i+1<ids.size()){SendMessage(edit,EM_SETSEL,-1,-1);SendMessage(edit,EM_REPLACESEL,FALSE,(LPARAM)L"\r");}
    }
    for(size_t i=1;i<ids.size();++i)if(noteRecords[ids[i]].kind==L"ordered-list" && noteRecords[ids[i-1]].kind==L"ordered-list"){
        SendMessage(edit,EM_SETSEL,starts[i],starts[i]);PARAFORMAT2 para{sizeof(para)};
        SendMessage(edit,EM_GETPARAFORMAT,0,(LPARAM)&para);para.dwMask=PFM_NUMBERINGSTYLE;para.wNumberingStyle|=PFNS_NEWNUMBER;
        SendMessage(edit,EM_SETPARAFORMAT,0,(LPARAM)&para);
    }
    auto blocks=splitNotes(edit);visibleNotes.clear();
    if(blocks.empty() && ids.size()==1 && controlText(edit).empty())blocks.push_back({0,0,L"",noteRecords[ids[0]].kind,readRtf(edit)});
    if(blocks.size()!=ids.size())throw runtime_error("record layout mismatch: "+to_string(blocks.size())+" blocks for "+to_string(ids.size())+" notes");
    for(size_t i=0;i<blocks.size();++i)visibleNotes.push_back(trackNote(ids[i],blocks[i]));
    SendMessage(edit,EM_SETSEL,0,0);SendMessage(edit,EM_EMPTYUNDOBUFFER,0,0);loadedView=readRtf(edit);
}
void loadNotes(const JsonObject& json){
    map<wstring,NoteRecord> records;
    map<wstring,map<wstring,double>> removed;
    auto readClock=[](const JsonObject& value){
        map<wstring,double> clock;
        for(auto tick:value){
            double count=tick.Value().GetNumber();if(tick.Key().empty() || !isfinite(count) || count<1 || floor(count)!=count || count>9007199254740990.)throw invalid_argument("note clock");
            clock[wstring(tick.Key())]=count;
        }
        if(clock.empty())throw invalid_argument("empty clock");return clock;
    };
    for(auto item:json.GetNamedObject(L"notes")){
        auto value=item.Value().GetObject();NoteRecord note;
        note.clock=readClock(value.GetNamedObject(L"clock"));
        if(value.GetNamedBoolean(L"deleted",false)){removed[wstring(item.Key())]=note.clock;continue;}
        auto source=value.GetNamedObject(L"source");note.sourceId=source.GetNamedString(L"deviceId");note.sourceName=source.GetNamedString(L"deviceName");
        auto author=value.GetNamedObject(L"modifiedBy");note.modifiedBy=author.GetNamedString(L"deviceId");note.modifiedByName=author.GetNamedString(L"deviceName");
        note.modifiedAt=value.GetNamedString(L"modifiedAt");note.kind=value.GetNamedString(L"kind");note.conflictOf=value.GetNamedString(L"conflictOf",L"");
        note.order=value.GetNamedNumber(L"order");note.rtf=hexDecode(value.GetNamedString(L"rtf"));
        if(item.Key().empty() || !isfinite(note.order) || note.order<=0 || note.sourceId.empty() || note.modifiedBy.empty() ||
           (note.kind!=L"paragraph" && note.kind!=L"unordered-list-item" && note.kind!=L"ordered-list") || note.rtf.rfind("{\\rtf",0)!=0)throw invalid_argument("note record");
        records.emplace(wstring(item.Key()),move(note));
    }
    if(json.HasKey(L"removedNotes"))for(auto item:json.GetNamedObject(L"removedNotes")){
        if(item.Key().empty())throw invalid_argument("removed note ID");
        auto clock=readClock(item.Value().GetObject());auto& prior=removed[wstring(item.Key())];
        for(auto& [id,tick]:clock)prior[id]=(std::max)(prior[id],tick);
    }
    for(auto& [id,clock]:removed)records.erase(id);
    noteRecords=move(records);removedNotes=move(removed);displayNotes();
}
void importLegacy(HWND control,const wstring& sourceId,const wstring& sourceName,double revision){
    auto blocks=splitNotes(control);size_t index=0;
    for(auto& block:blocks){
        auto id=L"import-"+hashId(winrt::to_string(sourceId)+":"+to_string(index++)+":"+block.rtf);
        NoteRecord note;note.sourceId=sourceId;note.sourceName=sourceName;note.modifiedBy=sourceId;note.modifiedByName=sourceName;
        note.kind=block.kind;note.rtf=block.rtf;note.order=(noteRecords.size()+1)*1024.;note.clock[sourceId]=revision;
        noteRecords.emplace(id,move(note));
    }
}
void migrateDeviceRecords(const JsonObject& json){
    noteRecords.clear();removedNotes.clear();HiddenEditor scratch;
    for(auto item:json.GetNamedObject(L"richText")){
        auto record=item.Value().GetObject();auto bytes=hexDecode(record.GetNamedString(L"rtf"));
        double revision=record.GetNamedNumber(L"revision");if(!isfinite(revision)||revision<1||floor(revision)!=revision)throw invalid_argument("legacy revision");
        if(bytes.rfind("{\\rtf",0)!=0)throw invalid_argument("legacy RTF");putRtf(scratch.window,bytes);
        importLegacy(scratch.window,wstring(item.Key()),wstring(record.GetNamedString(L"deviceName")),revision);
    }
    displayNotes();
}
string recordsJson(const string&){
    updateNoteRecords();ostringstream records;records<<'{';bool first=true;
    for(auto& [id,note]:noteRecords){
        JsonObject value,source,author,clock;
        source.SetNamedValue(L"deviceId",JsonValue::CreateStringValue(note.sourceId));source.SetNamedValue(L"deviceName",JsonValue::CreateStringValue(note.sourceName));
        author.SetNamedValue(L"deviceId",JsonValue::CreateStringValue(note.modifiedBy));author.SetNamedValue(L"deviceName",JsonValue::CreateStringValue(note.modifiedByName));
        value.SetNamedValue(L"source",source);value.SetNamedValue(L"modifiedBy",author);
        value.SetNamedValue(L"modifiedAt",JsonValue::CreateStringValue(note.modifiedAt));value.SetNamedValue(L"kind",JsonValue::CreateStringValue(note.kind));
        value.SetNamedValue(L"order",JsonValue::CreateNumberValue(note.order));
        if(!note.conflictOf.empty())value.SetNamedValue(L"conflictOf",JsonValue::CreateStringValue(note.conflictOf));
        for(auto& [device,tick]:note.clock)clock.SetNamedValue(device,JsonValue::CreateNumberValue(tick));value.SetNamedValue(L"clock",clock);
        ostringstream hex;writeHex(hex,note.rtf);value.SetNamedValue(L"rtf",JsonValue::CreateStringValue(winrt::to_hstring(hex.str())));
        records<<(first?"\n":",\n")<<"    "<<jsonQuote(id)<<": "<<winrt::to_string(value.Stringify());first=false;
    }
    records<<(first?"}":"\n  }");return records.str();
}
string removedNotesJson(){
    ostringstream out;out<<'{';bool first=true;
    for(auto& [id,ticks]:removedNotes){
        JsonObject clock;for(auto& [device,tick]:ticks)clock.SetNamedValue(device,JsonValue::CreateNumberValue(tick));
        out<<(first?"\n":",\n")<<"    "<<jsonQuote(id)<<": "<<winrt::to_string(clock.Stringify());first=false;
    }
    out<<(first?"}":"\n  }");return out.str();
}
