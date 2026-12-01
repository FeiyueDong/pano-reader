#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTextStream>

#include "common/JsonUtils.h"
#include "exchange/DataExchange.h"
#include "library/LibraryManager.h"
#include "storage/LibraryStore.h"

using namespace pano;

namespace {

int failures = 0;

bool check(bool ok, const QString &message)
{
    QTextStream(stdout) << (ok ? "PASS: " : "FAIL: ") << message << '\n';
    if (!ok)
        ++failures;
    return ok;
}

ExchangeSnapshot snapshot(LibraryManager &manager)
{
    return {manager.rootPath(), manager.libraryId(),
        sha256File(QDir(manager.rootPath()).filePath(QStringLiteral("library.json"))),
        manager.books(true, false), {}};
}

void largeZip64(const QDir &root)
{
    const qint64 length = (qint64(1) << 32) + 32768;
    const QString large = root.filePath(QStringLiteral("sparse.bin"));
    QFile data(large);
    if (!check(data.open(QIODevice::WriteOnly) && data.resize(length) && data.seek(length - 1)
                   && data.write("X", 1) == 1,
               QStringLiteral("create sparse source beyond 4 GiB")))
        return;
    data.close();
    const QString archive = root.filePath(QStringLiteral("大文件.panobook"));
    const QJsonObject header{{QStringLiteral("format"), QStringLiteral("pano-book-package")},
        {QStringLiteral("schema_version"), 1}, {QStringLiteral("mode"), QStringLiteral("light")}};
    QString error;
    if (!check(PackageArchive::write(archive, header, {{QStringLiteral("book/大文件.bin"), large, {}, {}}}, {}, &error),
               QStringLiteral("ZIP64 streaming writes >4 GiB member: %1").arg(error)))
        return;
    QJsonObject manifest;
    const bool verified = PackageArchive::unpack(archive, {}, &manifest, {}, &error);
    const auto member = manifest.value(QStringLiteral("files")).toArray().at(0).toObject();
    check(verified && member.value(QStringLiteral("size_bytes")).toInteger() == length
              && member.value(QStringLiteral("sha256")).toString() == QString::fromLatin1(sha256File(large).toHex()),
          QStringLiteral("ZIP64 streaming validation reads >4 GiB and matches SHA-256: %1").arg(error));
}

} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationVersion(QStringLiteral("0.2.0"));
    QTemporaryDir sandbox(QDir(QDir::tempPath()).filePath(QStringLiteral("pano-exchange-probe-XXXXXX")));
    if (!check(sandbox.isValid(), QStringLiteral("create isolated test workspace")))
        return 1;
    const QDir root(sandbox.path());
    qputenv("PANO_CONFIG_DIR", root.filePath(QStringLiteral("config")).toUtf8());
    if (app.arguments().contains(QStringLiteral("--large"))) {
        largeZip64(root);
        return failures ? 1 : 0;
    }
    QString error;
    LibraryManager manager;
    const QString library = root.filePath(QStringLiteral("origin"));
    if (!check(manager.createLibrary(library, &error), error))
        return 1;
    const QString pdf = QStringLiteral(PANO_SAMPLE_PDF);
    QStringList ids;
    if (!check(manager.importBooks({pdf}, ImportMode::Reference, false, &ids, nullptr, &error)
                   && ids.size() == 1, QStringLiteral("import the test reference: %1").arg(error)))
        return 1;
    const QString id = ids.first();
    const BookInfo original = manager.bookInfo(id, false);
    const QDir book(QDir(library).filePath(original.directory));
    check(book.mkpath(QStringLiteral("assets")), QStringLiteral("create formal resource directory"));
    QImage image(4, 3, QImage::Format_RGB32);
    image.fill(Qt::yellow);
    check(image.save(book.filePath(QStringLiteral("assets/图像.png")))
                  && image.save(book.filePath(QStringLiteral("assets/draft.png"))),
          QStringLiteral("create committed and draft resources"));
    check(manager.store()->writeReadingData(original.directory, id, {}, {}, {}, &error),
          QStringLiteral("seed formal reading data"));
    ReadingState reading;
    reading.pageIndex = 1;
    check(manager.updateReadingState(id, reading, &error), QStringLiteral("seed reading position"));

    auto source = snapshot(manager);
    source.draftAssets[id].insert(QStringLiteral("assets/draft.png"));
    QStringList warnings;
    const QString full = root.filePath(QStringLiteral("完整.panobook"));
    const QString light = root.filePath(QStringLiteral("轻量.panobook"));
    check(DataExchange::exportBook(source, id, ExchangeMode::Full, full, false, false, &warnings, {}, &error),
          QStringLiteral("full reference export: %1").arg(error));
    error.clear();
    check(DataExchange::exportBook(source, id, ExchangeMode::Light, light, false, false, &warnings, {}, &error),
          QStringLiteral("light reference export: %1").arg(error));
    check(!DataExchange::exportBook(source, id, ExchangeMode::Full, full, false, false, &warnings, {}, &error),
          QStringLiteral("export refuses to overwrite an existing archive"));
    const QString cancelled = root.filePath(QStringLiteral("cancelled.panobook"));
    check(!DataExchange::exportBook(source, id, ExchangeMode::Full, cancelled, false, false, &warnings,
                                   ArchiveControl{[] { return true; }, {}, {}}, &error)
              && !QFileInfo::exists(cancelled), QStringLiteral("cancelled export publishes nothing"));
    check(!PackageArchive::safeMember(QStringLiteral("../escape"))
              && !PackageArchive::safeMember(QStringLiteral("book/COM1.pdf"))
              && !PackageArchive::safeMember(QStringLiteral("book/record. ")),
          QStringLiteral("archive path rules reject traversal and nonportable names"));

    LibraryManager target;
    const QString destination = root.filePath(QStringLiteral("destination"));
    if (!check(target.createLibrary(destination, &error), QStringLiteral("create an independent target library")))
        return 1;
    BookPackage incoming;
    if (check(DataExchange::prepareBook(full, destination, &incoming, {}, &error),
              QStringLiteral("prepare full book package: %1").arg(error))) {
        const QDir staged(incoming.directory);
        const QString formal = QStringLiteral("assets/图像.png");
        check(incoming.document.id == id && incoming.document.mode == ImportMode::Copy
                  && sha256File(staged.filePath(QStringLiteral("source.pdf"))) == sha256File(pdf)
                  && sha256File(staged.filePath(formal)) == sha256File(book.filePath(formal))
                  && !staged.exists(QStringLiteral("assets/draft.png")) && incoming.reading.pageIndex == 1,
              QStringLiteral("full package retains official resources and omits the draft"));
        QString notice;
        check(target.publishBookPackage(incoming, &notice, &error) && notice.isEmpty()
                  && target.bookInfo(id, false).sourceAvailable && target.readingState(id).pageIndex == 1,
              QStringLiteral("publish full book and its scoped reading state: %1").arg(error));
    }

    BookPackage unbound;
    if (check(DataExchange::prepareBook(light, destination, &unbound, {}, &error),
              QStringLiteral("prepare light book package: %1").arg(error))) {
        check(DataExchange::sameBook(unbound, QDir(destination).filePath(target.bookInfo(id, false).directory)),
              QStringLiteral("same-book check ignores different valid source modes"));
        const QString independentId = newStableId();
        check(DataExchange::remapBook(&unbound, independentId, &error)
              && target.store()->setSourceOverride(independentId, pdf, &error)
              && target.publishBookPackage(unbound, nullptr, &error),
              QStringLiteral("publish independent book with remapped sidecars"));
        const auto restored = target.bookInfo(independentId, false);
        check(restored.schemaVersion == 3 && restored.sourceUnbound && !restored.sourceAvailable
                  && target.relocateSource(independentId, pdf, &error)
                  && target.bookInfo(independentId, false).sourceAvailable,
              QStringLiteral("unbound references ignore stale overrides until explicit SHA-256 binding"));
    }

    return failures ? 1 : 0;
}
