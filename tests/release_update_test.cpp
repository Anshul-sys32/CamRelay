#include "../desktop/release_update.h"
#include <cassert>
int main(){
    using namespace camrelay_update;
    const QByteArray json=R"([{"tag_name":"v0.1.9","draft":true,"assets":[]},{"tag_name":"v0.1.6","prerelease":true,"assets":[{"name":"CamRelay-Windows-x64-Setup.exe","size":123},{"name":"SHA256SUMS.txt","size":70}]},{"tag_name":"v0.1.7","assets":[]}])";
    if(newest(json,"0.1.5",installer).tag!="v0.1.6")return 1;
    if(!newest(json,"0.1.6",installer).tag.isEmpty())return 2;
    if(!version("v0.1.6-evil").isNull()||!version("v0.1.6/../").isNull())return 3;
    const QByteArray good=QByteArray(64,'a')+"  "+installer.toUtf8()+"\n";
    if(digest(good,installer)!=QByteArray(64,'a')||!digest(good+good,installer).isEmpty())return 4;
    if(!allowed(QUrl("https://release-assets.githubusercontent.com/a"))||allowed(QUrl("https://github.com.evil.example/a"))||allowed(QUrl("http://github.com/a")))return 5;
    return 0;
}
