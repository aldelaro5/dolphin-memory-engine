#include "ResultsListModel.h"

#include <QFontDatabase>

ResultsListModel::ResultsListModel(QObject* parent, MemScanner* scanner)
    : QAbstractTableModel(parent), m_scanner(scanner)
{
}

ResultsListModel::~ResultsListModel() = default;

int ResultsListModel::columnCount(const QModelIndex& parent) const
{
  (void)parent;

  return RESULT_COL_NUM;
}

int ResultsListModel::rowCount(const QModelIndex& parent) const
{
  (void)parent;

  if (m_scanner->getResultCount() > m_showThreshold)
    return 0;
  return static_cast<int>(m_scanner->getResultCount());
}

QVariant ResultsListModel::data(const QModelIndex& index, int role) const
{
  if (!index.isValid())
    return {};

  if (role == Qt::FontRole)
  {
    static const QFont s_fixedFont{QFontDatabase::systemFont(QFontDatabase::SystemFont::FixedFont)};
    return s_fixedFont;
  }

  if (role == Qt::DisplayRole)
  {
    switch (index.column())
    {
    case RESULT_COL_ADDRESS:
      return QString::number(m_scanner->getResultAddressAt(index.row()), 16).toUpper();
    case RESULT_COL_SCANNED:
      return QString::fromStdString(m_scanner->getFormattedScannedValueAt(index.row()));
    case RESULT_COL_CURRENT:
      return QString::fromStdString(m_scanner->getFormattedCurrentValueAt(index.row()));
    default:
      break;
    }
  }
  return {};
}

bool ResultsListModel::removeRows(int row, int count, const QModelIndex& parent)
{
  beginRemoveRows(parent, row, row + count - 1);
  for (int i = count - 1; i >= 0; i--)
    m_scanner->removeResultAt(row + i);
  endRemoveRows();

  return true;
}

u32 ResultsListModel::getResultAddress(const int row) const
{
  return m_scanner->getResultAddressAt(row);
}

QVariant ResultsListModel::headerData(int section, Qt::Orientation orientation, int role) const
{
  if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
  {
    switch (section)
    {
    case RESULT_COL_ADDRESS:
      return tr("Address");
    case RESULT_COL_SCANNED:
      return tr("Scanned");
    case RESULT_COL_CURRENT:
      return tr("Current");
    default:
      break;
    }
  }
  return {};
}

// Views may query rows while widgets are relaid out, so the scanner's results must only change
// inside a model reset.
void ResultsListModel::changeResults(const std::function<void()>& change)
{
  beginResetModel();
  change();
  endResetModel();
}

void ResultsListModel::refreshCurrentValues()
{
  const int rows{rowCount({})};
  if (rows == 0)
    return;
  emit dataChanged(index(0, RESULT_COL_CURRENT), index(rows - 1, RESULT_COL_CURRENT));
}

void ResultsListModel::setShowThreshold(const size_t showThreshold)
{
  beginResetModel();
  m_showThreshold = showThreshold;
  endResetModel();
}
