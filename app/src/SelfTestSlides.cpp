// --selftest: PowerPoint input (docs/37). A 3-page PDF made here becomes 3 slides; NextSlide /
// SelectSlide / PreviousSlide (the API, no Input: the only deck) move it and the picture follows; it
// stops at the last slide; the phone page's state names it; it comes back with the project. If
// LibreOffice can make a .pptx of that PDF, the .pptx is opened too (else SKIP).

#include "SelfTest.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "SlidesWeb.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#include <atomic>
#include <memory>
#include <thread>

namespace {

const QColor SlideColours[3] = {QColor(220, 30, 30), QColor(30, 200, 40), QColor(30, 40, 220)};

QString slidesDir()
{
	return QDir::tempPath() + QStringLiteral("/obsmix-selftest-slides");
}

// Which of the three slide colours the picture's centre is (-1: none).
int colourShown(const QImage &image)
{
	if (image.isNull())
		return -1;
	const QColor c = image.pixelColor(image.width() / 2, image.height() / 2);
	for (int i = 0; i < 3; i++)
		if (std::abs(c.red() - SlideColours[i].red()) < 40 && std::abs(c.green() - SlideColours[i].green()) < 40 &&
		    std::abs(c.blue() - SlideColours[i].blue()) < 40)
			return i;
	return -1;
}

// A 16:9 PDF with one page per slide colour, written by hand: Qt's PDF writer is not built in every Qt
// (the Windows one used by OBS has it off).
void writeDeck(const QString &path)
{
	QByteArray pdf = "%PDF-1.4\n";
	QList<qsizetype> offsets;
	auto object = [&](const QByteArray &body) {
		offsets.append(pdf.size());
		pdf += QByteArray::number(offsets.size()) + " 0 obj\n" + body + "\nendobj\n";
	};
	object("<< /Type /Catalog /Pages 2 0 R >>");
	object("<< /Type /Pages /Kids [3 0 R 5 0 R 7 0 R] /Count 3 >>");
	for (int i = 0; i < 3; i++) {
		const QColor &c = SlideColours[i];
		const QByteArray draw = QByteArray::number(c.redF(), 'f', 4) + ' ' + QByteArray::number(c.greenF(), 'f', 4) + ' ' +
					QByteArray::number(c.blueF(), 'f', 4) + " rg 0 0 720 405 re f";
		object("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 720 405] /Contents " + QByteArray::number(4 + 2 * i) + " 0 R >>");
		object("<< /Length " + QByteArray::number(draw.size()) + " >>\nstream\n" + draw + "\nendstream");
	}
	const qsizetype xref = pdf.size();
	pdf += "xref\n0 " + QByteArray::number(offsets.size() + 1) + "\n0000000000 65535 f \n";
	for (qsizetype at : offsets)
		pdf += QByteArray::number(at).rightJustified(10, '0') + " 00000 n \n";
	pdf += "trailer\n<< /Size " + QByteArray::number(offsets.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
	       QByteArray::number(xref) + "\n%%EOF\n";
	QFile file(path);
	if (file.open(QIODevice::WriteOnly))
		file.write(pdf);
}

struct Pptx {
	std::atomic<bool> done{false};
	QString file; // empty if LibreOffice could not make it
};

} // namespace

void SelfTest::addSlidesChecks()
{
	auto pptx = std::make_shared<Pptx>();
	add(3000, [] {}); // the app settles first (run alone with OBSMIX_SELFTEST_ONLY=slides)
	add(0, [this, pptx] {
		QDir(slidesDir()).removeRecursively();
		QDir().mkpath(slidesDir());
		const QString pdf = slidesDir() + QStringLiteral("/deck.pdf");
		writeDeck(pdf);
		const uint32_t before = obs_get_lagged_frames();
		slidesIn = engine->addFileInput(pdf);
		slidesAddLag = obs_get_lagged_frames() - before;
		lagBefore = obs_get_lagged_frames();
		// A .pptx of the same deck, if LibreOffice can make one (it needs its presentation part).
		std::thread([pptx, pdf] {
			QString soffice = QStandardPaths::findExecutable(QStringLiteral("soffice"));
#ifdef _WIN32
			const QString installed = qEnvironmentVariable("ProgramFiles") + QStringLiteral("/LibreOffice/program/soffice.exe");
			if (soffice.isEmpty() && QFileInfo::exists(installed))
				soffice = installed;
#endif
			if (!soffice.isEmpty()) {
				QProcess p;
				p.start(soffice, {QStringLiteral("-env:UserInstallation=") +
							  QUrl::fromLocalFile(slidesDir() + QStringLiteral("/profile")).toString(),
						  QStringLiteral("--headless"), QStringLiteral("--norestore"),
						  QStringLiteral("--infilter=impress_pdf_import"), QStringLiteral("--convert-to"),
						  QStringLiteral("pptx"), QStringLiteral("--outdir"), slidesDir() + QStringLiteral("/pptx"), pdf});
				p.waitForFinished(90000);
				const QString made = slidesDir() + QStringLiteral("/pptx/deck.pptx");
				if (QFileInfo::exists(made))
					pptx->file = made;
			}
			pptx->done = true;
		}).detach();
	});
	add(5000, [this] {
		const uint32_t lagged = obs_get_lagged_frames() - lagBefore;
		const bool made = slidesIn && slidesIn->type == InputType::Slides && slidesIn->photos;
		const int count = made ? int(slidesIn->photos->files.size()) : 0;
		const int first = made ? colourShown(render(slidesIn->source, 480, 270)) : -1;
		check(QStringLiteral("PowerPoint: PDF vira 3 slides, abre no primeiro, sem perder quadros"),
		      made && count == 3 && slidesIn->photos->index == 0 && first == 0 && lagged == 0,
		      QStringLiteral("type ok %1, slides %2, index %3, colour %4, lagged %5 (+%6 while adding)")
			      .arg(made)
			      .arg(count)
			      .arg(made ? slidesIn->photos->index : -1)
			      .arg(first)
			      .arg(lagged)
			      .arg(slidesAddLag));
		ApiFunctions::run(engine, QStringLiteral("NextSlide"), {});
	});
	add(700, [this] {
		slidesSeen[0] = slidesIn && slidesIn->photos ? slidesIn->photos->index : -1;
		slidesSeen[1] = slidesIn ? colourShown(render(slidesIn->source, 480, 270)) : -1;
		ApiFunctions::run(engine, QStringLiteral("SelectSlide"), {{QStringLiteral("Value"), QStringLiteral("3")}});
	});
	add(700, [this] {
		slidesSeen[2] = slidesIn && slidesIn->photos ? slidesIn->photos->index : -1;
		slidesSeen[3] = slidesIn ? colourShown(render(slidesIn->source, 480, 270)) : -1;
		ApiFunctions::run(engine, QStringLiteral("NextSlide"), {}); // the last one: stays
		slidesSeen[4] = slidesIn && slidesIn->photos ? slidesIn->photos->index : -1;
		ApiFunctions::run(engine, QStringLiteral("PreviousSlide"), {});
		slidesSeen[5] = slidesIn && slidesIn->photos ? slidesIn->photos->index : -1;
		check(QStringLiteral("PowerPoint: NextSlide / SelectSlide / PreviousSlide pela API, para no ultimo"),
		      slidesSeen[0] == 1 && slidesSeen[1] == 1 && slidesSeen[2] == 2 && slidesSeen[3] == 2 && slidesSeen[4] == 2 &&
			      slidesSeen[5] == 1,
		      QStringLiteral("next -> %1 (colour %2), select 3 -> %3 (colour %4), next at last -> %5, previous -> %6")
			      .arg(slidesSeen[0])
			      .arg(slidesSeen[1])
			      .arg(slidesSeen[2])
			      .arg(slidesSeen[3])
			      .arg(slidesSeen[4])
			      .arg(slidesSeen[5]));
		// The phone page's state, and the project.
		const QByteArray state = SlidesWeb::stateJson(engine);
		const bool phone = slidesIn && state.contains(slidesIn->key.toUtf8()) && state.contains("\"index\":2") &&
				   state.contains("\"count\":3") && !SlidesWeb::pictureFile(engine, slidesIn->key, 3).isEmpty();
		slidesCopy = slidesIn ? engine->inputFromJson(engine->inputJson(slidesIn), nullptr) : nullptr;
		check(QStringLiteral("PowerPoint: estado da pagina do celular"), phone, QString::fromUtf8(state.left(300)));
	});
	add(3000, [this] {
		const bool back = slidesCopy && slidesCopy->type == InputType::Slides && slidesCopy->photos &&
				  slidesCopy->photos->deck == slidesIn->photos->deck && slidesCopy->photos->files.size() == 3 &&
				  slidesCopy->photos->index == 1;
		check(QStringLiteral("PowerPoint: volta com o projeto no mesmo slide"), back,
		      QStringLiteral("copy %1, slides %2, index %3")
			      .arg(slidesCopy != nullptr)
			      .arg(slidesCopy && slidesCopy->photos ? int(slidesCopy->photos->files.size()) : -1)
			      .arg(slidesCopy && slidesCopy->photos ? slidesCopy->photos->index : -1));
		if (slidesCopy)
			engine->removeInput(slidesCopy);
		if (slidesIn)
			engine->removeInput(slidesIn);
		slidesCopy = slidesIn = nullptr;
	});
	// The .pptx: LibreOffice takes some seconds (its first start more).
	add(0, [this, pptx] {
		slidesWait.start();
		pptxStep(pptx);
	});
}

// Holds the sequence (this step runs again every 0.5 s, max 100 s) until the .pptx is made, then
// until its slides are.
void SelfTest::pptxStep(std::shared_ptr<void> state)
{
	auto pptx = std::static_pointer_cast<Pptx>(state);
	auto again = [this, state] {
		current--;
		steps[current].delayMs = 500;
		steps[current].run = [this, state] { pptxStep(state); };
	};
	const bool late = slidesWait.elapsed() > 100000;
	if (!pptx->done && !late)
		return again();
	if (pptx->done && !pptx->file.isEmpty() && !slidesIn)
		slidesIn = engine->addFileInput(pptx->file);
	if (slidesIn && slidesIn->photos && (slidesIn->photos->converting || slidesIn->photos->files.isEmpty()) && !late)
		return again();
	if (!pptx->done || pptx->file.isEmpty()) {
		report << QStringLiteral("SKIP  PowerPoint: .pptx  (LibreOffice Impress missing: it could not make a test .pptx)");
	} else {
		const int count = slidesIn && slidesIn->photos ? int(slidesIn->photos->files.size()) : -1;
		const int colour = slidesIn ? colourShown(render(slidesIn->source, 480, 270)) : -1;
		check(QStringLiteral("PowerPoint: .pptx vira slides"), count == 3 && colour == 0,
		      QStringLiteral("slides %1, colour %2, %3 ms").arg(count).arg(colour).arg(slidesWait.elapsed()));
	}
	if (slidesIn)
		engine->removeInput(slidesIn);
	slidesIn = nullptr;
	if (pptx->done)
		QDir(slidesDir()).removeRecursively();
}
