#include "common/TimeUtils.h"
#include "note/NoteDocumentBuilder.h"
#include "note/NoteDocumentExporter.h"
#include "note/NoteModel.h"
#include "note/NoteTree.h"

#include "miniz.h"

#include <QDir>
#include <QFile>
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
    const NoteDocumentResult report = NoteDocumentBuilder::build(
        tree, model, book, NoteDocumentOptions(), QStringLiteral("测试书"));
    check(report.ok, "book report builds");
    check(report.markdown.startsWith(QStringLiteral("# 测试书")), "book title is level one");
    check(report.markdown.contains(QStringLiteral("## 第一章")), "root group is level two");
    check(report.markdown.contains(QStringLiteral("### 深入")), "nested group is level three");
    check(report.markdown.contains(QStringLiteral("### 第一篇")), "note under root group is level three");
    check(report.markdown.contains(QStringLiteral("#### 正文标题")), "body heading is offset");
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
    QFile image(imagePath);
    check(image.open(QIODevice::WriteOnly), "create image");
    image.write("PNG");
    image.close();

    QString reportDir;
    check(NoteDocumentExporter::publishReport(bookDir,
                                              QStringLiteral("![图](assets/img.png)\n\n正文\n"),
                                              &reportDir, &error), "publish report with asset");
    check(QFile::exists(QDir(reportDir).filePath(QStringLiteral("report.md"))), "report.md written");
    check(QFile::exists(QDir(reportDir).filePath(QStringLiteral("assets/img.png"))), "asset copied");
    check(!QFile::exists(QDir(reportDir).filePath(QStringLiteral("../secret"))), "no traversal output");

    const QString zipPath = QDir(temp.path()).filePath(QStringLiteral("report.zip"));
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

    const bool missing = NoteDocumentExporter::publishReport(
        bookDir, QStringLiteral("![missing](assets/nope.png)\n"), &reportDir, &error);
    check(!missing, "missing referenced asset rejects report publish");
    check(QFile::exists(QDir(NoteDocumentExporter::reportDirectory(bookDir))
                            .filePath(QStringLiteral("report.md"))), "old report retained on failure");

    std::fprintf(stderr, failures ? "report probe failed (%d failures)\n" : "report probe passed\n",
                 failures);
    return failures ? 1 : 0;
}
