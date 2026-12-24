// Offline PP-OCRv5 mobile worker. stdin: PNG, stdout: UTF-8 or nothing on failure.
#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QStringList>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
struct Model {
    Ort::Session session;
    Ort::AllocatorWithDefaultOptions allocator;
    Ort::AllocatedStringPtr input = session.GetInputNameAllocated(0, allocator);
    Ort::AllocatedStringPtr output = session.GetOutputNameAllocated(0, allocator);

    Ort::Value run(const QImage &image, QSize size, bool detect)
    {
        auto scaled = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (scaled.isNull()) throw std::bad_alloc();
        const int area = size.width() * size.height();
        std::vector<float> pixels(3 * area);
        // Paddle models expect planar BGR; detection uses ImageNet normalization.
        constexpr float mean[] = {.485f, .456f, .406f}, deviation[] = {.229f, .224f, .225f};
        for (int y = 0; y < size.height(); ++y) {
            auto row = scaled.constScanLine(y);
            for (int x = 0; x < size.width(); ++x)
                for (int c = 0; c < 3; ++c) {
                    float v = row[3*x+c] / 255.f;
                    pixels[c*area + y*size.width()+x] = detect ? (v-mean[c])/deviation[c] : 2*v-1;
                }
        }
        int64_t shape[] = {1, 3, size.height(), size.width()};
        auto cpu = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        auto tensor = Ort::Value::CreateTensor<float>(cpu, pixels.data(), pixels.size(), shape, 4);
        const char *in = input.get(), *out = output.get();
        return std::move(session.Run(Ort::RunOptions{nullptr}, &in, &tensor, 1, &out, 1).front());
    }
};

// Desktop text is horizontal. Expand the detector's shrunken foreground islands
// back to line rectangles, retaining original pixels for recognition.
std::vector<QRect> lines(Model &detector, const QImage &image)
{
    const double scale = std::min(2.5, 1536.0 / std::max(image.width(), image.height()));
    auto align = [scale](int n) { return 32 * std::max(1, qRound(n*scale/32)); };
    const int w = align(image.width()), h = align(image.height());
    auto result = detector.run(image, {w,h}, true);
    if (result.GetTensorTypeAndShapeInfo().GetElementCount() != size_t(w*h)) return {};
    float *map = result.GetTensorMutableData<float>();
    std::vector<QRect> boxes;
    std::vector<int> queue;
    for (int i = 0; i < w*h; ++i) {
        if (map[i] < .3f) continue;
        queue.clear();
        double score = 0;
        auto visit = [&](int j) {
            if (map[j] >= .3f) {
                queue.push_back(j);
                score += map[j];
                map[j] = 0;
            }
        };
        visit(i);
        QRect box(i%w, i/w, 1, 1);
        for (size_t k = 0; k < queue.size(); ++k) {
            int j = queue[k];
            box |= QRect(j%w, j/w, 1, 1);
            if (j%w) visit(j-1);
            if (j%w+1 < w) visit(j+1);
            if (j >= w) visit(j-w);
            if (j+w < w*h) visit(j+w);
        }
        if (box.width()<4 || box.height()<3 || score < .55*queue.size()) continue;
        int pad = qRound(.75*box.width()*box.height()/(box.width()+box.height()));
        box.adjust(-pad,-pad,pad,pad);
        const double sx = double(image.width())/w, sy = double(image.height())/h;
        boxes.push_back(QRectF(box.x()*sx, box.y()*sy, box.width()*sx, box.height()*sy)
                            .toAlignedRect().intersected(image.rect()));
        if (boxes.size()>80) return {};
    }
    std::sort(boxes.begin(), boxes.end(), [](QRect a, QRect b){ return a.center().y()<b.center().y(); });
    return boxes;
}

QString decode(Model &model, const QStringList &keys, const QImage &crop)
{
    int width = std::clamp(qRound(48.0*crop.width()/crop.height()), 32, 2048);
    auto result = model.run(crop, {width,48}, false);
    auto shape = result.GetTensorTypeAndShapeInfo().GetShape();
    if (shape.size()!=3 || shape[0]!=1 || shape[2]!=keys.size()) return {};
    auto row = result.GetTensorData<float>();
    QString text;
    int previous = 0, count = 0;
    double confidence = 0;
    for (int t = 0; t < shape[1]; ++t, row += shape[2]) {
        int id = std::max_element(row, row+shape[2])-row;
        if (id && id!=previous) {
            confidence += row[id];
            ++count;
            text += keys[id];
        }
        previous = id;
    }
    return confidence >= .65*count ? text.trimmed() : QString();
}
}

int main(int argc, char **argv) try
{
    QCoreApplication app(argc, argv);
    QFile source;
    if (!source.open(stdin, QIODevice::ReadOnly)) return 1;
    auto image = QImage::fromData(source.readAll(), "PNG").convertToFormat(QImage::Format_BGR888);
    if (image.isNull() || qint64(image.width())*image.height()>10000000) return 1;
    Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "planux-ocr");
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(2);
    const auto dir = QFile::encodeName(app.applicationDirPath()+"/");
    Model detector{Ort::Session(env, (dir+"det.onnx").constData(), options)};
    auto boxes = lines(detector, image);
    if (boxes.empty()) return 1;
    Model reader{Ort::Session(env, (dir+"rec.onnx").constData(), options)};
    auto dictionary = reader.session.GetModelMetadata().LookupCustomMetadataMapAllocated("character", reader.allocator);
    if (!dictionary) return 1;
    auto keys = QString::fromUtf8(dictionary.get()).split('\n');
    keys.prepend(""); // CTC blank
    keys.append(" ");
    QStringList rows;
    for (auto start = boxes.begin(); start != boxes.end();) {
        auto end = start+1;
        while (end!=boxes.end() && end->center().y()-start->center().y()<std::min(start->height(),end->height())/2) ++end;
        std::sort(start,end,[](QRect a, QRect b){return a.left()<b.left();});
        QStringList row;
        for (; start!=end; ++start) {
            auto text = decode(reader, keys, image.copy(*start));
            if (text.isEmpty()) return 1; // avoid silently dropping uncertain lines
            row.append(text);
        }
        rows.append(row.join(' '));
    }
    auto bytes = rows.join('\n').toUtf8();
    return fwrite(bytes.constData(), 1, bytes.size(), stdout)==size_t(bytes.size()) ? 0 : 1;
} catch (const std::exception &) {
    return 1;
}
