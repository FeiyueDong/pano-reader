#include "common/DataCompatibility.h"
#include "common/JsonUtils.h"
#include "common/TimeUtils.h"
#include "note/NoteDocumentBuilder.h"
#include "note/NoteDocumentExporter.h"
#include "note/NoteModel.h"
#include "note/NoteTree.h"

#include "miniz.h"

#include <QDir>
#include <QColor>
#include <QFile>
#include <QImage>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

using namespace pano;

static int failures = 0;

static void check(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    } else {
        std::fprintf(stderr, "PASS: %s\n", message);
    }
}

static Note makeNote(const QString &id, const QString &title, const QString &markdown)
{
    Note note;
    note.id = id;
    note.title = title;
    note.markdown = markdown;
    note.createdAt = nowIsoUtc();
    note.modifiedAt = note.createdAt;
    return note;
}

int main()
{
    NoteTree tree;
    QString error;
    QString g1, g2, g3;
    check(tree.addGroup(QString(), QStringLiteral("第一章"), &g1, &error), "create root group");
    check(tree.addGroup(g1, QStringLiteral("深入"), &g2, &error), "create nested group");
    check(tree.addGroup(QString(), QStringLiteral("空章节"), &g3, &error), "create empty group");
    check(tree.addNote(g1, QStringLiteral("n1"), &error), "add note n1");
    check(tree.addNote(g2, QStringLiteral("n2"), &error), "add note n2");

    NoteModel model;
    check(model.insert(makeNote(QStringLiteral("n1"), QStringLiteral("第一篇"),
                                QStringLiteral("# 正文标题\n\n内容与 $x$。\n")),
                       &error), "insert note n1");
    check(model.insert(makeNote(QStringLiteral("n2"), QStringLiteral("第二篇"),
                                QStringLiteral("```\nunclosed\n")),
                       &error), "insert note n2");

    NoteDocumentRange book;
    QHash<QString, int> pages;
    pages.insert(QStringLiteral("n1"), 0);
    const NoteDocumentResult report = NoteDocumentBuilder::build(
        tree, model, book, NoteDocumentOptions(), QStringLiteral("测试书"), pages);
    check(report.ok, "book report builds");
    check(report.markdown.startsWith(QStringLiteral("# 测试书")), "book title is level one");
    check(report.markdown.contains(QStringLiteral("## 第一章")), "root group is level two");
    check(report.markdown.contains(QStringLiteral("### 深入")), "nested group is level three");
    check(report.markdown.contains(QStringLiteral("### 第一篇")), "note under root group is level three");
    check(report.markdown.contains(QStringLiteral("#### 正文标题")), "body heading is offset");
    check(report.markdown.contains(QStringLiteral("*原文：第 1 页*")), "source page map is zero-based");
    check(!report.markdown.contains(QStringLiteral("空章节")), "empty group omitted from book report");
    check(report.warnings.size() >= 1, "unclosed fence warning reported");
    check(report.noteCount == 2 && report.groupCount == 2, "report counts");
    check(report.entries.size() == 4, "report toc entries");

    NoteDocumentRange emptyGroup;
    emptyGroup.kind = NoteDocumentRangeKind::Group;
    emptyGroup.id = g3;
    const NoteDocumentResult empty = NoteDocumentBuilder::build(
        tree, model, emptyGroup, NoteDocumentOptions(), QStringLiteral("测试书"));
    check(empty.ok && empty.markdown.contains(QStringLiteral("暂无笔记")), "selected empty group keeps placeholder");

    QTemporaryDir temp;
    check(temp.isValid(), "temporary book directory");
    const QString bookDir = temp.path();
    check(QDir(bookDir).mkpath(QStringLiteral("assets")), "create book assets");
    const QString imagePath = QDir(bookDir).filePath(QStringLiteral("assets/img.png"));
    QImage image(8, 8, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(QStringLiteral("#336699")));
    check(image.save(imagePath, "PNG"), "create image");

    QFile unrelated(QDir(bookDir).filePath(QStringLiteral("assets/unrelated.png")));
    check(unrelated.open(QIODevice::WriteOnly) && unrelated.write("other note") > 0,
          "create unrelated attachment");
    unrelated.close();
    const QString markdown = QStringLiteral("![图]\n\n[图]: <assets/img.png>\n\n"
                                           "    ![example](assets/unrelated.png)\n");
    QString reportDir;
    check(NoteDocumentExporter::publishReport(bookDir, markdown, &reportDir, &error),
          "publish report with a shortcut image reference");
    check(QFile::exists(QDir(reportDir).filePath(QStringLiteral("report.md"))), "report.md written");
    check(QFile::exists(QDir(reportDir).filePath(QStringLiteral("assets/img.png"))), "asset copied");
    QJsonObject marker;
    check(readJsonObject(QDir(reportDir).filePath(QStringLiteral(".pano-report")), &marker, &error)
              && checkHeader(marker, QStringLiteral("pano-report")),
          "owned report marker has the current data version");
    check(!QFile::exists(QDir(reportDir).filePath(QStringLiteral("../secret"))), "no traversal output");

    check(!NoteDocumentExporter::writeZip(reportDir,
                                          QDir(bookDir).filePath(QStringLiteral("inside.zip")),
                                          QStringLiteral("测试书"), &error),
          "zip target inside book rejected");
    QTemporaryDir zipTemp;
    check(zipTemp.isValid(), "temporary zip directory");
    const QDir output(zipTemp.path());
    const QString singleNote = output.filePath(QStringLiteral("One note.md"));
    check(NoteDocumentExporter::writeNoteMarkdown(bookDir, QStringLiteral("笔记"),
                                                   markdown, singleNote, &error),
          "export single note with a shortcut image reference");
    QFile exportedNote(singleNote);
    check(exportedNote.open(QIODevice::ReadOnly)
              && exportedNote.readAll().contains("[图]: <One%20note.assets/assets/img.png>")
              && QFile::exists(output.filePath(QStringLiteral("One note.assets/assets/img.png")))
              && !QFile::exists(output.filePath(QStringLiteral("One note.assets/assets/unrelated.png"))),
          "rewrite image destination and copy only the referenced asset");
    check(!NoteDocumentExporter::writeNoteMarkdown(bookDir, QStringLiteral("笔记"),
                                                    markdown, singleNote, &error),
          "existing Markdown export is not overwritten");
    const QString zipPath = QDir(zipTemp.path()).filePath(QStringLiteral("report.zip"));
    check(NoteDocumentExporter::writeZip(reportDir, zipPath, QStringLiteral("测试书"), &error),
          "write zip");
    mz_zip_archive archive;
    memset(&archive, 0, sizeof(archive));
    check(mz_zip_reader_init_file(&archive, zipPath.toUtf8().constData(), 0) != 0,
          "zip reader opens output");
    const mz_uint count = mz_zip_reader_get_num_files(&archive);
    check(count == 2, "zip contains report and one asset");
    for (mz_uint i = 0; i < count; ++i) {
        char name[512] = {};
        mz_zip_reader_get_filename(&archive, i, name, sizeof(name));
        const QString entry = QString::fromUtf8(name);
        check(!entry.startsWith('/') && !entry.contains(QStringLiteral("..")),
              "zip entry path is safe");
        check(entry.startsWith(QStringLiteral("测试书_阅读笔记/")), "zip has single root directory");
    }
    mz_zip_reader_end(&archive);
    check(!NoteDocumentExporter::writeZip(reportDir, zipPath, QStringLiteral("测试书"), &error),
          "existing zip is not overwritten");

    const QString legacyBook = QDir(temp.path()).filePath(QStringLiteral("legacy"));
    check(QDir(legacyBook).mkpath(QStringLiteral("export/report")), "create legacy report dir");
    check(!NoteDocumentExporter::publishReport(legacyBook, QStringLiteral("新报告\n"), &reportDir, &error),
          "unmarked legacy report is refused");
    check(QFile::exists(QDir(legacyBook).filePath(QStringLiteral("export/report"))),
          "legacy report left untouched");

    const QString oldMarker = QDir(legacyBook).filePath(QStringLiteral("export/report/.pano-report"));
    const QJsonObject oldHeader{{QStringLiteral("format"), QStringLiteral("pano-report")},
                                {QStringLiteral("schema_version"), 1},
                                {QStringLiteral("kind"), QStringLiteral("book")}};
    check(writeJsonObjectAtomic(oldMarker, oldHeader, &error), "seed a development report marker");
    const QByteArray originalMarker = sha256File(oldMarker);
    check(!NoteDocumentExporter::publishReport(legacyBook, QStringLiteral("替换报告"), &reportDir, &error)
              && sha256File(oldMarker) == originalMarker,
          "development report marker cannot authorize replacement");

    NoteTree deepTree;
    QString d1, d2, d3, d4, d5, d6, d7;
    deepTree.addGroup(QString(), QStringLiteral("G1"), &d1, &error);
    deepTree.addGroup(d1, QStringLiteral("G2"), &d2, &error);
    deepTree.addGroup(d2, QStringLiteral("G3"), &d3, &error);
    deepTree.addGroup(d3, QStringLiteral("G4"), &d4, &error);
    deepTree.addGroup(d4, QStringLiteral("G5"), &d5, &error);
    deepTree.addGroup(d5, QStringLiteral("G6"), &d6, &error);
    deepTree.addGroup(d6, QStringLiteral("G7"), &d7, &error);
    NoteModel deepModel;
    deepModel.insert(makeNote(QStringLiteral("n1"), QStringLiteral("Deep"), QStringLiteral("正文\n")), &error);
    deepTree.addNote(d7, QStringLiteral("n1"), &error);
    QHash<QString, int> deepPages;
    deepPages.insert(QStringLiteral("n1"), 0);
    const NoteDocumentResult deep = NoteDocumentBuilder::build(
        deepTree, deepModel, NoteDocumentRange(), NoteDocumentOptions(), QStringLiteral("深书"),
        deepPages);
    check(deep.ok && deep.markdown.contains(QStringLiteral("- **G7**")),
          "level seven heading becomes list item");
    check(deep.markdown.contains(QStringLiteral("  - **Deep**")),
          "deep note heading is indented list item");
    check(deep.markdown.contains(QStringLiteral("    *原文：第 1 页*")),
          "deep note source line follows list container indent");

    const bool missing = NoteDocumentExporter::publishReport(
        bookDir, QStringLiteral("![missing](assets/nope.png)\n"), &reportDir, &error);
    check(!missing, "missing referenced asset rejects report publish");
    check(QFile::exists(QDir(NoteDocumentExporter::reportDirectory(bookDir))
                            .filePath(QStringLiteral("report.md"))), "old report retained on failure");

    QFile broken(QDir(bookDir).filePath(QStringLiteral("assets/broken.png")));
    check(broken.open(QIODevice::WriteOnly) && broken.write("not an image") > 0,
          "create broken image fixture");
    broken.close();
    check(!NoteDocumentExporter::publishReport(
              bookDir, QStringLiteral("![broken](assets/broken.png)\n"), &reportDir, &error),
          "undecodable image rejects report publish");
    check(!NoteDocumentExporter::publishReport(
              bookDir, QStringLiteral("![remote](https://example.com/a.png)\n"), &reportDir, &error),
          "external image rejects report publish");

    std::fprintf(stderr, failures ? "report probe failed (%d failures)\n" : "report probe passed\n",
                 failures);
    return failures ? 1 : 0;
}
