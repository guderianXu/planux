#include "workspaces.h"
#include "files.h"
using Files::within;

namespace {
struct Finding {
    QString group, title, impact;
    bool movable = false;
};
const QStringList globalDirs{
    ".cache/pip",         ".cache/uv",           ".npm/_cacache",      ".local/share/pnpm/store",
    ".cache/yarn",        ".cache/ccache",       ".cargo/registry",    ".gradle/caches",
    ".m2/repository",     ".cache/go-build",     ".cache/huggingface", ".ollama/models",
    ".cache/torch",       ".cache/triton",       ".cache/modelscope",  ".cache/torch_extensions",
    ".cache/whisper",     ".cache/transformers", ".cache/vllm",        ".cache/flashinfer",
    ".cache/onnxruntime", ".cache/wandb",        ".nv/ComputeCache",   ".triton/cache"};

Finding classifyDev(const Entry &e, qint64 newest, qint64 now) {
    const auto name = e.path.section('/', -1);
    const auto lower = name.toLower();
    const auto age = now - newest;
    const bool idle = age >= 7 * 86400;
    const bool stale = age >= 30 * 86400;
    const QString wait = idle ? "" : " · 近 7 天仍有更新，已保护";
    if (e.directory()) {
        static const QHash<QString, QString> caches{{".ipynb_checkpoints", "Notebook 自动保存"},
                                                    {".pytest_cache", "pytest 缓存"},
                                                    {".ruff_cache", "Ruff 缓存"},
                                                    {".mypy_cache", "类型检查缓存"},
                                                    {".hypothesis", "测试用例库"},
                                                    {".aider.tags.cache.v3", "Aider 代码索引"},
                                                    {".aider.tags.cache.v4", "Aider 代码索引"},
                                                    {".aider.tags.cache", "Aider 代码索引"},
                                                    {".codex-tmp", "Codex 临时目录"},
                                                    {".torchinductor", "TorchInductor 编译缓存"},
                                                    {"torch_extensions", "PyTorch 扩展缓存"},
                                                    {"torchinductor_cache", "TorchInductor 编译缓存"},
                                                    {"__triton_cache__", "Triton 内核缓存"},
                                                    {"__pycache__", "Python 字节码"}};
        if (name == ".playwright-mcp" || name == "playwright-report" || name == "test-results" ||
            name == "allure-results" || name == "coverage" || name == "htmlcov")
            return {"实验记录", "自动化测试报告与截图", "可能是复现问题的唯一证据，先核实是否已归档"};
        if (name == ".ipynb_checkpoints" || name == ".hypothesis" || name == ".codex-tmp")
            return {"临时与备份", caches[name], "可能含未保存内容或回归样本，需人工核对"};
        if (caches.contains(name))
            return {"可重建缓存", caches[name], "下次运行时重建" + wait, idle};
        if (e.path.endsWith("/.triton/cache") || e.path.endsWith("/.nv/ComputeCache") ||
            e.path.endsWith("/.cache/triton") || e.path.endsWith("/.cache/flashinfer"))
            return {"可重建缓存", "GPU 内核缓存", "首次运行会重新编译" + wait, idle};
        static const QRegularExpression ckpt(
            "^(checkpoint[-_]?[0-9]+|checkpoints|global_step[0-9]+|epoch[-_][0-9]+)$",
            QRegularExpression::CaseInsensitiveOption);
        if (ckpt.match(name).hasMatch())
            return {"训练资产", "训练检查点", "可能包含优化器、权重和断点续训状态，保留"};
        if (name == "wandb" || name == "mlruns" || name == "lightning_logs" || name == "tensorboard" ||
            name == "mlartifacts")
            return {"实验记录", name, "实验指标、离线运行和产物可能尚未同步"};
        if (name == ".cursor" || name == ".claude" || name == ".codex" || name == ".continue")
            return {"工具数据", name, "可能包含项目指令、会话和工具配置，不自动删除"};
        if (e.rule.page == "ai" || e.path.endsWith("/.cache/modelscope") ||
            e.path.endsWith("/.cache/torch") || e.path.endsWith("/.cache/whisper") ||
            e.path.endsWith("/.cache/transformers"))
            return {"训练资产", "模型与数据仓库", "可能含本地模型和共享数据块，保留"};
        if (e.rule.page == "dev") {
            bool deps = name == "node_modules" || name == "target" || name == "build" ||
                        e.rule.name == "pip" || e.rule.name == "npm" || e.rule.name == "Yarn" ||
                        e.rule.name == "ccache";
            return {"开发产物", e.rule.name, e.rule.impact + (deps ? wait : QString()), deps && idle};
        }
        if (e.rule.page == "git")
            return {"开发产物", "Git 对象库", "由 Git 管理，禁止直接删除"};
        if (e.path.endsWith("/.cache/wandb") || e.path.endsWith("/.cache/vllm") ||
            e.path.endsWith("/.cache/onnxruntime"))
            return {"工具数据", name, "可能存在共享缓存或未上传内容，需人工复核"};
        return {};
    }
    const auto ext = lower.section('.', -1);
    static const QSet<QString> weights{"pt",   "pth", "ckpt",  "safetensors", "gguf", "onnx",  "tflite",
                                       "lora", "h5",  "keras", "engine",      "pkl",  "joblib"};
    if (weights.contains(ext) || lower == "pytorch_model.bin" || lower == "adapter_model.bin" ||
        lower == "optimizer.bin")
        return {"训练资产", "模型权重或序列化状态", "可能是唯一的训练成果，保留"};
    if (name.startsWith("events.out.tfevents.") || name.startsWith(".aider.chat.history") ||
        name.startsWith(".aider.input.history") || name == "trainer_state.json")
        return {"实验记录", "训练或助手历史", "包含训练指标或输入历史，仅统计文件元数据"};
    if (ext == "incomplete" || ext == "part" || ext == "partial" || ext == "crdownload")
        return {"临时与备份", "未完成下载", "可能仍可断点续传" + wait, idle};
    if (ext == "backup" || ext == "bak" || ext == "orig" || ext == "rej" || ext == "patch" ||
        name.endsWith('~') || ext == "swp" || ext == "diff")
        return {"临时与备份", "代码备份或补丁", "可能包含未合并修改，需人工比对"};
    if (ext == "tmp" || ext == "temp" || lower.startsWith("tmp-") || lower.startsWith("scratch-") ||
        lower.startsWith("debug-") || lower.startsWith("codex-tmp") || lower.startsWith("claude-tmp") ||
        lower.startsWith("临时") || lower.startsWith("调试") || name.startsWith(".tmp-") ||
        lower.startsWith("tmp_") || lower.startsWith("temp_") || lower.startsWith("debug_") ||
        lower.startsWith("scratch_"))
        return {"临时与备份", "疑似临时文件", "命名仅作线索，脚本和数据需人工核对" + wait,
                idle && (ext == "tmp" || ext == "temp")};
    if (stale && (ext == "log" || lower.contains(".log.")))
        return {"实验记录", "超过 30 天的日志", "移除后无法检索对应的历史记录", true};
    if (ext == "pyc" || ext == "pyo")
        return {"可重建缓存", "独立字节码", "可能缺少对应源码，仅供检查"};

    return {};
}
} // namespace

void Workspaces::analyze(Engine &engine, bool global, Control &control) {
    auto &items = engine.items;
    const int scan = scans.size() - 1;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QVector<qint64> latest(items.size());
    QVector<int> owner(items.size(), -1);
    QMap<int, QStringList> projects;
    QHash<int, qint64> partialBytes;
    QHash<int, int> partialCount;
    static const QRegularExpression generated(
        R"(/(node_modules|site-packages|vendor|[.]venv|venv|[.]git|target|[.]cache|__pycache__|[.]tox|[.]gradle|dist|CMakeFiles)/)");

    static const QHash<QString, QString> markers{{"package.json", "Node.js"},
                                                 {"pyproject.toml", "Python"},
                                                 {"requirements.txt", "Python"},
                                                 {"setup.py", "Python"},
                                                 {"Cargo.toml", "Rust"},
                                                 {"CMakeLists.txt", "CMake"},
                                                 {"go.mod", "Go"},
                                                 {"pom.xml", "Maven"},
                                                 {"build.gradle", "Gradle"},
                                                 {"Makefile", "Make"},
                                                 {"build.gradle.kts", "Gradle"},
                                                 {"oe-init-build-env", "Yocto"},
                                                 {".git", "Git"},
                                                 {"environment.yml", "Conda"},
                                                 {"train.py", "训练"},
                                                 {"model_index.json", "Diffusers"},
                                                 {"adapter_config.json", "PEFT"}};
    for (int i = items.size() - 1; i >= 0; --i) {
        const auto &e = items[i];
        latest[i] = qMax(latest[i], qint64(e.stamp.stx_mtime.tv_sec));
        if (i)
            latest[e.parent] = qMax(latest[e.parent], latest[i]);
        auto marker = markers.value(e.path.section('/', -1));
        if (i && !global && !marker.isEmpty() && !generated.match(e.path.mid(engine.root.size())).hasMatch())
            projects[e.parent] << marker;
        if (!e.directory() && (e.path.endsWith(".incomplete") || e.path.endsWith(".part"))) {
            partialBytes[i] = e.bytes;
            partialCount[i] = 1;
        }
        if (i && partialCount.contains(i)) {
            partialBytes[e.parent] += partialBytes[i];
            partialCount[e.parent] += partialCount[i];
        }
    }
    QMap<int, QString> labels;
    QSet<QString> types;
    for (auto it = projects.begin(); it != projects.end(); ++it) {
        it.value().removeDuplicates();
        labels[it.key()] = items[it.key()].path + " · " + it.value().join(" / ");
        for (auto &type : it.value())
            types << type;
    }
    const int first = entries.size();
    qint64 candidateBytes = 0;
    QVector<int> top(items.size(), -1);
    for (int i = 1; i < items.size() && control.proceed(); ++i) {
        const auto &e = items[i];
        if (S_ISLNK(e.stamp.stx_mode))
            continue;
        owner[i] = projects.contains(e.parent) ? e.parent : owner[e.parent];
        top[i] = top[e.parent];
        if (top[i] >= 0 && !entries[top[i]].movable)
            continue;
        auto finding = classifyDev(e, latest[i], now);
        if (top[i] >= 0) {
            auto &parent = entries[top[i]];
            const bool bytecode = parent.name == "Python 字节码" && finding.title == "独立字节码";
            if (parent.name == "Python 字节码" && !e.directory() && !bytecode)
                parent.movable = false;
            if (e.locked || !e.complete || (!bytecode && !finding.group.isEmpty() && !finding.movable))
                parent.movable = false;
            continue;
        }
        if (finding.group.isEmpty())
            continue;
        const auto project = global ? QString("全局开发缓存") : labels.value(owner[i], engine.root);
        bool can = finding.movable && e.complete && engine.allowed(e, "move");
        if (e.directory() && partialCount.contains(i))
            finding.impact +=
                QString(" · 含 %1 个未完成下载，合计 %2").arg(partialCount[i]).arg(sizeText(partialBytes[i]));
        if (e.locked || !e.complete)
            finding.impact += " · 仅分析";
        top[i] = entries.size();
        entries.append({scan, i, finding.group, finding.title, finding.impact, project, can});
    }
    // A filename is not proof that a backup is redundant. Only compare a
    // sibling that was actually observed in this scan, using pinned files.
    QHash<QString, int> originals;
    static const QRegularExpression suffix(R"(([.]bak|[.]orig|[.]backup|~)$)",
                                           QRegularExpression::CaseInsensitiveOption);
    for (int i = first; i < entries.size(); ++i) {
        const auto &candidate = entries[i];
        if (candidate.group != "临时与备份")
            continue;
        const auto &file = items[candidate.item];
        if (file.directory() || file.locked || file.stamp.stx_size > 64 * 1024 * 1024)
            continue;
        QString target = file.path;
        target.remove(suffix);
        if (target != file.path)
            originals.insert(target, -1);
    }
    if (!originals.isEmpty()) {
        for (int n = 1; n < items.size(); ++n) {
            auto it = originals.find(items[n].path);
            if (it != originals.end() && !items[n].directory() && !items[n].locked)
                it.value() = n;
        }
        for (int i = first; i < entries.size() && control.proceed(); ++i) {
            auto &candidate = entries[i];
            if (candidate.group != "临时与备份")
                continue;
            const auto &file = items[candidate.item];
            if (file.directory() || file.locked || file.stamp.stx_size > 64 * 1024 * 1024)
                continue;
            QString path = file.path;
            path.remove(suffix);
            int id = originals.value(path, -1);
            if (path == file.path || id < 0)
                continue;
            bool identical = false;
            if (items[id].stamp.stx_size == file.stamp.stx_size) {
                auto a = fingerprint(file, control, false);
                auto b = fingerprint(items[id], control, false);
                if (a.isEmpty() || b.isEmpty())
                    continue;
                identical = a == b;
            }
            candidate.name = identical ? "与原件相同的备份" : "内容不同的备份";
            candidate.impact =
                identical ? "SHA-256 与同目录原件一致，移除前请复核" : "可能含独有修改，请保留并比对";
        }
    }
    for (int i = first; i < entries.size(); ++i) {
        auto &candidate = entries[i];
        if (candidate.movable)
            candidateBytes += items[candidate.item].bytes;
        else if (!candidate.impact.contains("仅分析"))
            candidate.impact += " · 仅分析";
    }
    auto typeNames = types.values();
    typeNames.sort();
    summary << QVariantMap{{"path", global ? QString("全局开发缓存") : engine.root},
                           {"size", sizeText(items[0].bytes)},
                           {"types", typeNames.join(" / ")},
                           {"projects", global ? 0 : projects.size()},
                           {"count", entries.size() - first},
                           {"eligible", sizeText(candidateBytes)},
                           {"skipped", engine.skipped},
                           {"index", engine.diskIndex}};
}

QVariantMap Workspaces::page(const QVariantMap &args, bool review) const {
    QVariantList rows;
    const auto group = args["group"].toString(), term = args["term"].toString().trimmed();
    int offset = qMax(0, args["offset"].toInt()), count = 0;
    qint64 bytes = 0;
    auto append = [&](int id) {
        const auto &c = entries[id];
        const auto &e = scans[c.scan]->items[c.item];
        if (!review && ((!group.isEmpty() && group != c.group) ||
                        (!term.isEmpty() &&
                         !(e.path + " " + c.name + " " + c.project).contains(term, Qt::CaseInsensitive))))
            return;
        bytes += e.bytes;
        if (count++ < offset || rows.size() >= 80)
            return;
        rows << QVariantMap{
            {"id", id},
            {"name", c.name},
            {"path", e.path},
            {"project", c.project},
            {"group", c.group},
            {"impact", c.impact},
            {"size", sizeText(e.bytes)},
            {"can", c.movable},
            {"date", QDateTime::fromSecsSinceEpoch(e.stamp.stx_mtime.tv_sec).toString("yyyy-MM-dd")}};
    };
    if (review) {
        for (int i : pending)
            append(i);
    } else
        for (int i = 0; i < entries.size(); ++i)
            append(i);
    return {{"workspaces", true}, {"summary", summary},      {"status", status}, {"rows", rows},
            {"count", count},     {"size", sizeText(bytes)}, {"review", review}, {"offset", offset}};
}

QVariantMap Workspaces::request(const QString &op, const QVariantMap &args, Control &control) {
    if (op == "wsPage")
        return page(args, !pending.isEmpty());
    if (op == "wsCancel") {
        pending.clear();
        return page(args);
    }
    if (op == "wsPlan") {
        pending.clear();
        QSet<int> selected;
        for (const auto &v : args["ids"].toList()) {
            bool ok;
            int i = v.toInt(&ok);
            if (ok && i >= 0 && i < entries.size() && entries[i].movable && !selected.contains(i)) {
                pending << i;
                selected.insert(i);
            }
        }
        return page(args, !pending.isEmpty());
    }
    if (op == "wsExecute") {
        if (pending.isEmpty() || guard != args["protect"].toString()) {
            status = "清单或保护范围已改变，请重新扫描";
            pending.clear();
            return page({});
        }
        for (int n : pending)
            scans[entries[n].scan]->plan << entries[n].item;
        QStringList results;
        for (auto &worker : scans)
            if (!worker->plan.isEmpty() && !control.stop) {
                worker->action = "move";
                worker->execute(control);
                results << worker->message;
            }
        status = results.join("\n");
    }
    pending.clear();
    entries.clear();
    scans.clear();
    summary.clear();
    if (op != "wsScan") {
        if (op == "wsReset")
            status.clear();
        return page({});
    }
    status.clear();
    guard = args["protect"].toString();
    const auto home = QDir::homePath();
    QStringList globals;
    for (auto &name : globalDirs)
        globals << home + "/" + name;
    QStringList roots;
    for (auto path : args["paths"].toStringList()) {
        path = QDir::cleanPath(path);
        if (!path.startsWith('/') || path == "/" || path.contains(QChar::Null)) {
            status += "无效工作区 " + path + "\n";
            continue;
        }
        if (std::any_of(roots.cbegin(), roots.cend(), [&](auto &p) { return within(path, p); }))
            continue;
        roots.removeIf([&](auto &p) { return within(p, path); });
        roots << path;
    }
    if (args["global"].toBool())
        roots << QString();
    for (const auto &path : roots) {
        if (!control.proceed())
            break;
        const bool global = path.isEmpty();
        const auto root = global ? home : path;
        auto worker = std::make_shared<Engine>();
        worker->workspace = true;
        worker->home = home;
        for (auto skip : args["excluded"].toStringList())
            if (skip.startsWith('/'))
                worker->excluded << QDir::cleanPath(skip);
        if (global)
            worker->included = globals;
        else
            for (auto &g : globals)
                if (within(g, root) && g != root)
                    worker->excluded << g;
        if (global)
            for (auto &p : roots)
                if (!p.isEmpty() && p != home &&
                    std::any_of(globals.cbegin(), globals.cend(), [&](auto &g) { return within(p, g); }))
                    worker->excluded << p;
        if (std::any_of(worker->excluded.cbegin(), worker->excluded.cend(),
                        [&](auto &p) { return within(root, p); }) ||
            within(root, guard) || within(root, TrashStore::homeRoot())) {
            status += "已排除 " + root + "\n";
            continue;
        }
        for (auto &g : QStringList{guard, home + "/.ssh", home + "/.gnupg", home + "/.pki",
                                   home + "/.local/share/keyrings", TrashStore::ledgerRoot(),
                                   QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)})
            if (!g.isEmpty())
                worker->excluded << g;
        if (std::any_of(worker->excluded.cbegin(), worker->excluded.cend(),
                        [&](auto &p) { return within(root, p); })) {
            status += "受保护目录 " + root + "\n";
            continue;
        }
        worker->index.workspaceKey =
            QString::fromLatin1(QCryptographicHash::hash((global ? "global" : "project") + root.toUtf8(),
                                                         QCryptographicHash::Sha256)
                                    .toHex());
        worker->scan("scan", {{"root", root}, {"protect", guard}}, control);
        if (!worker->ready) {
            status += root + " · " + worker->message + "\n";
            continue;
        }
        scans << worker;
        analyze(*worker, global, control);
    }
    if (control.stop) {
        scans.clear();
        summary.clear();
        entries.clear();
        status = "扫描已停止，未移动文件";
    }
    std::sort(entries.begin(), entries.end(), [&](const Candidate &a, const Candidate &b) {
        auto &x = scans[a.scan]->items[a.item], &y = scans[b.scan]->items[b.item];
        return x.bytes == y.bytes ? x.path < y.path : x.bytes > y.bytes;
    });
    return page(args);
}
