#include "SudoRequest.h"
#include <cassert>

int main() {
    auto request=[](QList<QByteArray> args,QByteArray tag="plaagent") {
        const QList<QByteArray> prefix{"/usr/bin/sudo","-A","-k","-p",tag,"--"};
        return (prefix+args).join('\0')+'\0';
    };
    auto reject=[](const QByteArray &bytes) {
        const auto result=SudoRequest::parse(bytes);
        assert(result.command.isEmpty() && result.action.isEmpty());
    };
    const auto fixed=request({"/usr/libexec/planux-actions/system-space"},"planux");
    assert(SudoRequest::parse(fixed).action=="system-space");
    reject(fixed+QByteArray("arg\0",4));
    reject(request({"/usr/bin/id"},"planux"));
    reject(request({"/usr/libexec/planux-actions/system-space"}));
    const auto valid=request({"/usr/bin/id","-u","空 格","<b>","a\"b",""});
    const auto parsed=SudoRequest::parse(valid);
    assert(parsed.action.isEmpty());
    assert(parsed.command==QStringLiteral(R"(["/usr/bin/id","-u","空 格","<b>","a\"b",""])"));
    reject(valid.chopped(2)); // Remove both the empty argument and the preceding terminator.
    reject(QByteArray(valid).replace("-k","-S"));
    reject(QByteArray(valid).replace("/usr/bin/sudo","sudo"));
    reject(request({"/usr/bin/../id"}));
    reject(request({"/tmp/id"}));
    reject(request({"/usr/bin/sudo","-i"}));
    reject(request({"/usr/bin/id","abc\n"}));
    reject(request({"/usr/bin/id","a\xe2\x80\xae"}));
    reject(request({"/usr/bin/id","\xff"}));
    reject(request({"/usr/bin/id",QByteArray(4096,'x')}));
    QList<QByteArray> many{"/usr/bin/id"};
    for (int i=0;i<64;i++) many.append("x");
    reject(request(many));
}
