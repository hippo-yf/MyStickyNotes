#include "../main.cpp"
#include <iostream>
void require(bool ok,const char* message){if(!ok)throw runtime_error(message);}
void style(const wchar_t* first,const wchar_t* last,WORD numbering){
    auto text=controlText(edit);auto start=text.find(first),end=text.find(last)+wcslen(last);
    SendMessage(edit,EM_SETSEL,start,end);PARAFORMAT2 para{sizeof(para)};
    para.dwMask=PFM_NUMBERING|PFM_NUMBERINGSTART|PFM_NUMBERINGSTYLE;para.wNumbering=numbering;para.wNumberingStart=1;para.wNumberingStyle=PFNS_PAREN;
    SendMessage(edit,EM_SETPARAFORMAT,0,(LPARAM)&para);
}
void replaceText(const wchar_t* from,const wchar_t* to){auto text=controlText(edit);auto pos=text.find(from);require(pos!=wstring::npos,"find text");SendMessage(edit,EM_SETSEL,pos,pos+wcslen(from));SendMessage(edit,EM_REPLACESEL,TRUE,(LPARAM)to);}
size_t activeCount(){size_t n=0;for(auto& [id,note]:noteRecords)if(!note.deleted)++n;return n;}
int wmain(int argc,wchar_t** argv)try{
    winrt::init_apartment(winrt::apartment_type::single_threaded);require(argc==2,"test directory");base=argv[1];fs::create_directories(base);file=base/L"notes.json";
    LoadLibrary(L"Msftedit.dll");edit=CreateWindow(MSFTEDIT_CLASS,L"",WS_POPUP|ES_MULTILINE,0,0,400,200,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
    require(edit!=nullptr,"editor");initializeDevice();auto identity=deviceId;initializeDevice();require(identity==deviceId,"stable device identity");
    SetWindowText(edit,L"普通一\r普通二\r无序一\r无序二\r有序一\r有序二\r有序三\r末尾");
    style(L"无序一",L"无序二",PFN_BULLET);style(L"有序一",L"有序三",PFN_ARABIC);
    auto blocks=splitNotes(edit);require(blocks.size()==6,"two paragraphs, two bullets, one ordered list, tail");
    require(blocks[2].kind==L"unordered-list-item" && blocks[3].kind==L"unordered-list-item","bullet entries separate");
    require(blocks[4].kind==L"ordered-list" && blocks[4].text==L"有序一\r有序二\r有序三","whole ordered list");
    updateNoteRecords();require(activeCount()==6,"six records");auto initial=noteRecords;auto visible=visibleNotes;
    updateNoteRecords();for(auto& [id,note]:noteRecords)require(note.clock==initial[id].clock,"unchanged save preserves clock");
    auto second=visibleNotes[1].id;noteRecords[second].sourceId=L"other-device";noteRecords[second].sourceName=L"Other device";
    replaceText(L"普通二",L"修改二");updateNoteRecords();require(visibleNotes[1].id==second,"edited remote record keeps ID");
    require(noteRecords[second].sourceId==L"other-device" && noteRecords[second].modifiedBy==deviceId && !noteRecords[second].modifiedAt.empty(),"origin and modification metadata");
    for(auto& [id,note]:noteRecords)if(id!=second)require(note.clock==initial[id].clock,"unrelated records untouched");
    auto listId=visibleNotes[4].id;replaceText(L"有序二",L"第二项已改");updateNoteRecords();require(visibleNotes[4].id==listId && activeCount()==6,"list edit retains one ID");
    auto before=controlText(edit);displayNotes();require(controlText(edit)==before,"render exact text");require(visibleNotes.size()==6,"render same segmentation");
    initial=noteRecords;updateNoteRecords();for(auto& [id,note]:noteRecords)require(note.clock==initial[id].clock,"round trip no artificial edit");
    SendMessage(edit,EM_SETSEL,0,0);SendMessage(edit,EM_REPLACESEL,TRUE,(LPARAM)L"新增\r");updateNoteRecords();require(activeCount()==7 && visibleNotes[2].id==second,"insert does not shift identities");
    auto deleted=visibleNotes[0].id;replaceText(L"新增\r",L"");updateNoteRecords();require(!noteRecords.count(deleted) && removedNotes.count(deleted) && activeCount()==6,"deleted content removed, sync marker retained");
    auto saved=JsonObject::Parse(winrt::to_hstring(recordsJson(readRtf(edit))));require(!saved.HasKey(deleted),"deleted record absent from notes JSON");
    auto tail=visibleNotes.back().id;auto oldClock=noteRecords[tail].clock;auto text=controlText(edit);auto pos=text.find(L"末尾");
    initial=noteRecords;
    SendMessage(edit,EM_SETSEL,pos,pos+2);CHARFORMAT2 cf{sizeof(cf)};cf.dwMask=CFM_BOLD|CFM_FACE;cf.dwEffects=CFE_BOLD;wcscpy_s(cf.szFaceName,L"Consolas");SendMessage(edit,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&cf);
    updateNoteRecords();require(noteRecords[tail].clock!=oldClock,"format-only edit updates note");
    for(auto& [id,note]:noteRecords)if(id!=tail)require(note.clock==initial[id].clock,"font change only updates selected note");
    for(auto& color:colors)color=RGB(0,0,0);deriveScrollColors();dirty=true;require(save(),"save format 6");initial=noteRecords;before=controlText(edit);require(load(),"load format 6");require(controlText(edit)==before && noteRecords.size()==initial.size(),"metadata/text round trip");
    // Saving an untouched older file must still refresh the writer version.
    ifstream stored(file);string bytes((istreambuf_iterator<char>(stored)),{});stored.close();
    auto stale=JsonObject::Parse(winrt::to_hstring(bytes));stale.SetNamedValue(L"appVersion",JsonValue::CreateStringValue(L"0.0.0"));
    {ofstream output(file);output<<winrt::to_string(stale.Stringify());}
    require(load() && !dirty && versionNeedsSave,"older writer version requires metadata save");initial=noteRecords;
    require(save() && !versionNeedsSave,"version-only save succeeds");
    ifstream updated(file);bytes.assign(istreambuf_iterator<char>(updated),{});updated.close();
    require(JsonObject::Parse(winrt::to_hstring(bytes)).GetNamedString(L"appVersion")==winrt::to_hstring(NOTE_VERSION),"appVersion overwritten");
    for(auto& [id,note]:noteRecords)require(note.clock==initial[id].clock && note.modifiedAt==initial[id].modifiedAt,"version save does not change note modification metadata");
    // A plain paragraph that happens to contain '1.' is not an actual numbered list.
    SetWindowText(edit,L"1. plain\r2. plain");SendMessage(edit,EM_SETSEL,0,-1);PARAFORMAT2 plain{sizeof(plain)};plain.dwMask=PFM_NUMBERING;SendMessage(edit,EM_SETPARAFORMAT,0,(LPARAM)&plain);
    require(splitNotes(edit).size()==2,"literal numbering is plain paragraphs");
    SetWindowText(edit,L"");updateNoteRecords();require(activeCount()==0,"clear all notes");dirty=true;require(save()&&load()&&activeCount()==0,"empty note set round trip");
    SetWindowText(edit,L"same\rsame");updateNoteRecords();auto kept=visibleNotes[0].id;auto removed=visibleNotes[1].id;
    SendMessage(edit,EM_SETSEL,4,-1);SendMessage(edit,EM_REPLACESEL,TRUE,(LPARAM)L"");updateNoteRecords();
    require(visibleNotes[0].id==kept && !noteRecords.count(removed) && removedNotes.count(removed),"duplicate text deletion keeps surviving identity");
    noteRecords.clear();visibleNotes.clear();SetWindowText(edit,L"alpha\rbeta");updateNoteRecords();auto alpha=visibleNotes[0].id,beta=visibleNotes[1].id;
    SetWindowText(edit,L"beta\ralpha");updateNoteRecords();require(visibleNotes[0].id==beta && visibleNotes[1].id==alpha,"reordered paragraphs retain source IDs");
    noteRecords[alpha].order=1024;noteRecords[beta].order=1024;displayNotes();initial=noteRecords;updateNoteRecords();
    require(noteRecords[alpha].clock==initial[alpha].clock && noteRecords[beta].clock==initial[beta].clock,"concurrent order ties do not manufacture edits");
    SetWindowText(edit,L"first\r\rthird\r");updateNoteRecords();before=controlText(edit);displayNotes();require(controlText(edit)==before && activeCount()==4,"blank paragraphs round trip");
    noteRecords.clear();visibleNotes.clear();SetWindowText(edit,L"one\rtwo\rthree\rfour");style(L"one",L"four",PFN_ARABIC);
    auto start=controlText(edit).find(L"three");SendMessage(edit,EM_SETSEL,start,start);PARAFORMAT2 restart{sizeof(restart)};
    restart.dwMask=PFM_NUMBERINGSTYLE|PFM_NUMBERINGSTART;restart.wNumberingStyle=PFNS_PAREN|PFNS_NEWNUMBER;restart.wNumberingStart=1;SendMessage(edit,EM_SETPARAFORMAT,0,(LPARAM)&restart);
    require(splitNotes(edit).size()==2,"restarted ordered lists are separate records");updateNoteRecords();before=controlText(edit);displayNotes();require(visibleNotes.size()==2 && controlText(edit)==before,"adjacent complete ordered lists round trip");
    auto timerWindow=CreateWindow(L"STATIC",L"",WS_POPUP,0,0,100,100,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
    saveDelaySeconds=1;syncDelayMinutes=3;auto now=GetTickCount64();noteChanged(timerWindow);
    require(syncDeadline>=now+180000 && syncDeadline<=GetTickCount64()+180000,"auto sync uses configured minutes");
    require(saveDeadline>=now+1000 && saveDeadline<=GetTickCount64()+1000,"local save retains independent delay");
    syncDeadline=0;now=GetTickCount64();noteChanged(timerWindow);
    require(pendingSync && syncDeadline>=now+180000,"every edit restarts sync countdown");
    KillTimer(timerWindow,1);KillTimer(timerWindow,autoSyncTimer);DestroyWindow(timerWindow);
    std::cout<<"PASS: paragraph/list grouping, stable IDs, cross-device edit provenance, timestamps, unaffected records, insertion, deletion, formatting, round trip\n";
    DestroyWindow(edit);return 0;
}catch(const exception& e){std::cerr<<e.what()<<"\n";for(auto& b:splitNotes(edit))std::cerr<<winrt::to_string(b.kind)<<":"<<winrt::to_string(b.text)<<"\n";return 1;}
