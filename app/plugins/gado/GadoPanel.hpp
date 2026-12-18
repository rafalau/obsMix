#pragma once

// Cattle auction plugin (docs/48): the operation panel beside List / Audio Mixer.

#include "GadoData.hpp"

#include <QHash>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTimer;
namespace obsmix {
class Host;
}

class GadoPanel : public QWidget {
	Q_OBJECT

public:
	GadoPanel(obsmix::Host *host, QWidget *parent = nullptr);
	void saveNow(); // obsMix is closing: written before it goes (blocking, once)

private:
	void loaded(const Gado::Data &data);
	void fillAuctions();
	void fillLots();
	void chooseLot(int index); // the bid goes back to zero
	void showValues();
	void send(bool all = false); // to the title chosen in GC..., and the JSON at /api/plugin/gado
	void publish();
	QString jsonAddress() const;
	void changed(); // saved a moment later, on a worker thread
	void editAuctions();
	void editOutput();
	void setBid(double bid);
	QString valueText(const QString &id) const;
	Gado::Lot *lot();

	obsmix::Host *host;
	Gado::Data data;
	bool ready = false;
	int lotIndex = -1;
	double bid = 0;
	QHash<QString, QString> sent; // field -> text last sent to the title
	QTimer *saveTimer = nullptr;

	QComboBox *auctionBox = nullptr, *lotBox = nullptr;
	QLineEdit *number = nullptr, *animals = nullptr, *kg = nullptr, *arroba = nullptr, *perKg = nullptr,
		  *perArroba = nullptr, *bidEdit = nullptr;
	QLabel *status = nullptr;
};
