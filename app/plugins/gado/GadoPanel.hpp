#pragma once

// Cattle auction plugin (docs/48): the operation panel beside List / Audio Mixer.

#include "GadoData.hpp"

#include <QElapsedTimer>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
namespace obsmix {
class Host;
}

class GadoPanel : public QWidget {
	Q_OBJECT

public:
	GadoPanel(obsmix::Host *host, QWidget *parent = nullptr);
	void saveNow(); // obsMix is closing: written before it goes (blocking, once)
	void showSettings(QWidget *parent); // recording folder, GC input, recording quality

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void loaded(const Gado::Data &data);
	void fillAuctions();
	void fillLots();
	void chooseLot(int index); // the bid goes back to zero
	void showValues();
	void send(); // the JSONs at /api/plugin/gado and /api/plugin/gado-telefones
	QString jsonAddress(const QString &name) const;
	void changed(); // saved a moment later, on a worker thread
	void editAuctions();
	// ENTER GC: Overlay 1 In with the GC input and the lot's recording; TAKE GC OUT: Overlay 1 Out, the video
	// saved as LOT-ANIMALS-WEIGHT.mp4 in the folder (its List gets it).
	void enterGc();
	void takeGcOut();
	void discardRecording();
	bool startLotRecording();
	void showGcState();
	void message(const QString &text);
	void setBid(double bid);
	QString valueText(const QString &id) const;
	Gado::Lot *lot();

	obsmix::Host *host;
	Gado::Data data;
	bool ready = false;
	int lotIndex = -1;
	double bid = 0;
	QTimer *saveTimer = nullptr;

	QComboBox *auctionBox = nullptr, *lotBox = nullptr;
	QLineEdit *number = nullptr, *animals = nullptr, *kg = nullptr, *arroba = nullptr, *perKg = nullptr,
		  *perArroba = nullptr, *bidEdit = nullptr;
	QLabel *operationUrl = nullptr, *phonesUrl = nullptr;
	QPushButton *gcButton = nullptr, *discardButton = nullptr;
	QLabel *recLabel = nullptr;
	QTimer *recTimer = nullptr;
	QElapsedTimer recClock;
	bool onAir = false;
};
