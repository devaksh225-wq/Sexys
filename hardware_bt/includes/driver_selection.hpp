#pragma once
#include <cstdio>
#include <cstring>

namespace driver_selection {
// Every backend this project ever implemented still has its name here.
// name() is called with whatever value is actually in use (diagnostics,
// status lines, the config-driven path), so a value that is no longer
// offered in the prompt must still print as itself rather than "None".
inline const char* name(int choice){
    switch(choice){case 2:return "Bing";case 3:return "Paradise";case 4:return "TWT";case 5:return "WIND";case 6:return "NB9 (ANOTHER)";case 7:return "DitPro";default:return "None";}
}
// Only Paradise (3) and TWT (4) are selectable now -- the KPM-style
// backends (Bing, WIND, NB9, DitPro) are off the list as asked. Their
// numeric codes are deliberately NOT reused or renumbered: every
// dispatch site in driver.h switches on these exact values, so keeping
// Paradise at 3 and TWT at 4 means nothing downstream changes and a
// stale value cannot silently land on a different backend.
inline int parse(const char* text){
    if(!text)return 0;
    while(*text==' '||*text=='\t'||*text=='\r'||*text=='\n')++text;
    if(*text!='3'&&*text!='4')return 0;
    const int choice=*text++-'0';
    while(*text==' '||*text=='\t'||*text=='\r'||*text=='\n')++text;
    return *text?0:choice;
}
inline int prompt(FILE* input,FILE* output){
    std::fputs("\n3. Paradise Driver\n4. TWT Driver\n",output);
    char line[64];
    while(true){
        std::fputs("Select driver (3-4): ",output);std::fflush(output);
        if(!std::fgets(line,sizeof(line),input))return 0;
        if(!std::strchr(line,'\n')&&!std::feof(input)){
            int c;while((c=std::fgetc(input))!='\n'&&c!=EOF){}
        }else if(const int choice=parse(line))return choice;
        std::fputs("Invalid driver choice; enter 3 or 4.\n",output);
    }
}
}
