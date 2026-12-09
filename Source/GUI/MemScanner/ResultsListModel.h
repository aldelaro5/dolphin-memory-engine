#pragma once

#include <functional>

#include <QAbstractTableModel>

#include "../../MemoryScanner/MemoryScanner.h"

class ResultsListModel : public QAbstractTableModel
{
  Q_OBJECT

public:
  enum
  {
    RESULT_COL_ADDRESS = 0,
    RESULT_COL_SCANNED,
    RESULT_COL_CURRENT,
    RESULT_COL_NUM
  };

  ResultsListModel(QObject* parent, MemScanner* scanner);
  ~ResultsListModel() override;

  ResultsListModel(const ResultsListModel&) = delete;
  ResultsListModel(ResultsListModel&&) = delete;
  ResultsListModel& operator=(const ResultsListModel&) = delete;
  ResultsListModel& operator=(ResultsListModel&&) = delete;

  int columnCount(const QModelIndex& parent) const override;
  int rowCount(const QModelIndex& parent) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
  bool removeRows(int row, int count, const QModelIndex& parent) override;

  u32 getResultAddress(int row) const;
  void changeResults(const std::function<void()>& change);
  void refreshCurrentValues();
  void setShowThreshold(size_t showThreshold);

private:
  MemScanner* m_scanner;
  size_t m_showThreshold{};
};
